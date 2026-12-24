// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Test executable only. Link the real transport, route every IOKit call solely
// into the local software SMMU/CP fixture and the kernel's C++ ABI dispatcher.
use backend_xnu_adreno::{transport::iokit::*, *};
use metal_plan::{GpuBackendPrimitives, ResourceAllocRequest};
use native_metal_schema::*;
use std::cell::RefCell;
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};

#[link(name = "emitter")]
unsafe extern "C" {
    fn nm_pm4_a740_supports_chip(chip: u32) -> u32;
}
fn emits_for(chip: u32) -> bool { unsafe { nm_pm4_a740_supports_chip(chip) != 0 } }

#[link(name = "wirefixture")]
unsafe extern "C" {
    fn host_gpu_open() -> i32;
    fn host_gpu_close() -> i32;
    fn host_gpu_call(m: u32, i: *const u8, n: usize, o: *mut u8, z: usize) -> i32;
    fn host_gpu_map(t: u32, p: *mut u64, n: *mut u64) -> i32;
    fn host_gpu_live_objects() -> u32;
    fn host_gpu_submissions() -> u32;
}
const BAD: i32 = 0xe00002c2_u32 as i32;
const NO: i32 = 0xe00002c7_u32 as i32;
const PORT: u32 = 0x321;
const CONNECT: u32 = 0xabc;
static FAULT: AtomicU32 = AtomicU32::new(0);
static CLOSED: AtomicU32 = AtomicU32::new(0);
thread_local! { static TRACE: RefCell<Vec<(u32, usize, usize)>> = const { RefCell::new(vec![]) }; }
fn trace() -> Vec<(u32, usize, usize)> {
    TRACE.with(|v| v.take())
}

#[unsafe(no_mangle)]
unsafe extern "C" fn IOServiceOpen(port: u32, _: u32, kind: u32, out: *mut u32) -> i32 {
    if port != PORT || kind != 0x4147 || out.is_null() {
        return BAD;
    }
    unsafe {
        *out = CONNECT;
        host_gpu_open()
    }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn IOServiceClose(c: u32) -> i32 {
    if c != CONNECT {
        return BAD;
    }
    CLOSED.fetch_add(1, Relaxed);
    unsafe { host_gpu_close() }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn IOConnectCallStructMethod(
    c: u32,
    m: u32,
    i: *const u8,
    n: usize,
    o: *mut u8,
    z: *mut usize,
) -> i32 {
    if c != CONNECT {
        return BAD;
    }
    let len = if z.is_null() { 0 } else { unsafe { *z } };
    TRACE.with(|v| v.borrow_mut().push((m, n, len)));
    let fault = FAULT.load(Relaxed);
    if fault == 1 && m == 1 {
        return NO;
    }
    // IOExternalMethodDispatch sizes checked independently in check_kc.py.
    const SIZES: [(usize, usize); 17] = [
        (0, 24),
        (16, 8),
        (32, 8),
        (8, 0),
        (3104, 8),
        (16, 0),
        (0, 8),
        (0, 16),
        (80, 0),
        (80, 80),
        (8, 8),
        (8, 0),
        (8, 16),
        (16, 0),
        (0, 64),
        (16, 8),
        (16, 8),
    ];
    if !(1..=17).contains(&m) {
        return NO;
    }
    if (n, len) != SIZES[(m - 1) as usize] {
        return BAD;
    }
    if n > 0 && i.is_null() || len > 0 && o.is_null() {
        return BAD;
    }
    let rc = unsafe { host_gpu_call(m, i, n, o, len) };
    if rc != 0 {
        return BAD;
    }
    unsafe {
        match (fault, m) {
            (2, 1) | (3, 15) => *z = len - 1,
            (4, 15) => o.cast::<u32>().write_unaligned(0x43050a01),
            (6, 15) => *z = len + 1,
            (5, 1) => o.cast::<u32>().write_unaligned(3),
            _ => {}
        }
    }
    0
}
#[unsafe(no_mangle)]
unsafe extern "C" fn IOConnectMapMemory64(
    c: u32,
    t: u32,
    _: u32,
    p: *mut u64,
    z: *mut u64,
    _: u32,
) -> i32 {
    if c != CONNECT || t == 0xc0de || t == 0x464e {
        return NO;
    }
    unsafe { host_gpu_map(t, p, z) }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn IOConnectUnmapMemory64(c: u32, _: u32, _: u32, _: u64) -> i32 {
    if c == CONNECT { 0 } else { BAD }
}

#[test]
fn wire() {
    // Never fall back to the old tunnel, including when the environment requests it.
    for fault in 1..=6 {
        FAULT.store(fault, Relaxed);
        let count = CLOSED.load(Relaxed);
        let result = IoKitAdrenoTransport::open(PORT)
            .and_then(|io| XnuAdrenoBackend::new_for_emitter(io, 1, emits_for));
        let err = result.err().expect("invalid device accepted");
        let query = (1, 0, 24);
        if matches!(fault, 3 | 4 | 6) {
            assert_eq!(trace(), [query, query, (15, 0, 64)]);
            if fault == 4 {
                assert_eq!(err, XnuAdrenoError::UnsupportedChip(0x43050a01));
            } else {
                assert!(matches!(err, XnuAdrenoError::AbiMismatch(_)));
            }
        } else {
            assert_eq!(trace(), [query]);
        }
        assert_eq!(CLOSED.load(Relaxed), count + 1);
    }
    FAULT.store(0, Relaxed);
    let io = IoKitAdrenoTransport::open(PORT).unwrap();
    let (c, t) = io.wait_fence_handle().unwrap();
    let mut b = XnuAdrenoBackend::new_for_emitter(io, 1, emits_for).unwrap();
    assert_eq!(
        trace(),
        vec![(1, 0, 24), (1, 0, 24), (15, 0, 64), (11, 8, 8), (8, 0, 16)]
    );
    assert_eq!(b.device_info().chip_id, 0x44050001);
    assert_eq!(t, u32::MAX);
    assert!(!b.manifest_submit_active());
    assert_eq!(b.set_priority(1, 2), Err(XnuAdrenoError::UnsupportedMethod(17)));
    for m in [17, 18, 19, 20, 21, 0x7001] {
        assert_eq!(
            call_tunnel_raw(c, t, m, &[], &mut []),
            Err(XnuAdrenoError::UnsupportedMethod(m))
        );
    }
    assert!(trace().is_empty());
    let free = b.free_iova_bytes();
    #[repr(align(4096))]
    struct Page([u8; 4096]);
    let mut page = Page([0; 4096]);
    let req = ResourceAllocRequest {
        kind: ResourceKind::ExternalIoSurface as u16,
        size_bytes: 4096,
        align_bytes: 4096,
        layout: ImageLayout::Linear as u16,
        pixel_format: PixelFormat::Bgra8Unorm as u16,
        width: 64,
        height: 16,
        stride_bytes: 256,
        visibility: NmVisibilityContract {
            coherency_mode: CoherencyMode::HostImportExplicitMaint as u32,
            cpu_access_mask: 3,
            gpu_access_mask: 3,
            capability_flags: 0,
        },
        external_handle: Some(page.0.as_mut_ptr() as u64),
    };
    let prep = b.prepare_host_import(&req).unwrap();
    let outcome = execute_prepared_host_import_tunnel_raw(c, t, &prep);
    let surface = b.finish_prepared_host_import(prep, outcome).unwrap();
    assert!(b.bo_is_imported(surface.token));
    assert_eq!(
        surface.visibility.coherency_mode,
        CoherencyMode::HostImportExplicitMaint as u32
    );
    b.make_gpu_visible(surface.token).unwrap();
    let owned = ResourceAllocRequest {
        kind: ResourceKind::Buffer as u16,
        external_handle: None,
        ..req
    };
    let prep = b.prepare_owned_alloc(&owned).unwrap();
    let outcome = execute_prepared_owned_alloc_tunnel_raw(c, t, &prep);
    let buf = b.finish_prepared_owned_alloc(prep, outcome).unwrap();
    b.write_bo(buf.token, 0, b"test").unwrap();
    b.make_gpu_visible(buf.token).unwrap();
    let nop = [0x70100001, 0];
    let f = b.submit_ibs(&[&nop], None, 1_000_000).unwrap();
    assert!(b.wait(f, 1_000_000).unwrap());
    b.retire(f).unwrap();
    let prep = b
        .prepare_submit_ib_segments_with_manifest(
            &[IbSubmitSegment {
                ib1_words: &nop,
                ib2_words: &[],
                ib2_patches: &[],
            }],
            &[ScopedImportAccess {
                token: surface.token,
                is_write: true,
                cpu_tag: 0,
            }],
            None,
            1_000_000,
        )
        .unwrap();
    let outcome = execute_prepared_submit_tunnel_raw(c, t, &prep);
    let f = b.finish_prepared_submit(prep, outcome).unwrap();
    wait_fence_tunnel_raw(c, t, f.value, 1_000_000).unwrap();
    poll_status_tunnel_raw(c, t).unwrap();
    b.retire(f).unwrap();
    assert_eq!(unsafe { host_gpu_submissions() }, 2);
    b.make_cpu_visible(surface.token).unwrap();
    for token in [surface.token, buf.token] {
        let prep = b.prepare_free_bo(token).unwrap();
        let outcome = execute_prepared_free_bo_tunnel_raw(c, t, &prep);
        b.finish_free_bo(prep, outcome).unwrap();
    }
    b.purge_ib_pool();
    assert_eq!(b.free_iova_bytes(), free);
    assert_eq!(unsafe { host_gpu_live_objects() }, 0);
    drop(b);
    let ops = trace();
    assert_eq!(ops.iter().filter(|x| **x == (5, 3104, 8)).count(), 2);
    assert_eq!(ops.iter().filter(|x| **x == (6, 16, 0)).count(), 2);
    for m in [2, 3, 4, 5, 6, 8, 12, 13, 14, 16] {
        assert!(ops.iter().any(|x| x.0 == m), "missing {m}: {ops:?}");
    }
    eprintln!("A830 direct, two kernel submissions, no leaked BOs, {ops:?}");
}

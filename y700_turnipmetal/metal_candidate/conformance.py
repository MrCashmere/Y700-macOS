# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Additional AIR tests. Run alongside the staged tests/metal/compiler on the software Vulkan driver."""
import ctypes as c
import struct
import unittest

import air
import lab
from test_stages import corners, fragment, varying


def slots(nir):
    inspect = lab._compiler.texture_slots
    inspect.argtypes = [c.c_char_p, c.c_size_t, c.POINTER(c.c_uint8), c.c_size_t]
    inspect.restype = c.c_int
    out = (c.c_uint8 * 16)()
    count = inspect(nir, len(nir), out, len(out))
    if count <= 0:
        raise ValueError("expected texture instructions in a single serialized stage")
    return list(out[:count])


class TextureAccess(unittest.TestCase):
    def test_read_and_size(self):
        heap = lab.Heap()
        image = heap.texture(1, 109, 16, 3, 1)  # VK_FORMAT_R32G32B32A32_SFLOAT
        values = tuple(float(i) / 16 for i in range(12))
        lab.upload(image, struct.pack('<12f', *values))
        source = air.kernel("""%q = insertelement <2 x i32> zeroinitializer, i32 %i, i32 0
%r0 = call <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1) %t, <2 x i32> %q, i32 0, i32 1)
%r1 = call i32 @air.get_width_texture_2d(ptr addrspace(1) %t, i32 0)""", [], ['<4 x float>', 'i32'],
                            """declare <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1), <2 x i32>, i32, i32)
declare i32 @air.get_width_texture_2d(ptr addrspace(1), i32)""",
                            extra=[('ptr addrspace(1) %t', '!"air.texture", !"air.location_index", i32 0, i32 1, !"air.read"')])
        nir, stage = lab.compile(air.assemble(source), lab.COMPUTE)
        pixels, widths = lab.Buffer(bytes(48)), lab.Buffer(bytes(12))
        lab.dispatch(nir, stage, lab.record(stage, heap, {0: pixels.address, 1: widths.address}, {0: image}),
                     (1, 1, 1), (3, 1, 1))
        self.assertEqual(struct.unpack('<12f', pixels.bytes()), values)
        self.assertEqual(struct.unpack('<3I', widths.bytes()), (3, 3, 3))
        self.assertEqual(slots(nir), [0, 0])

    def test_varying_heap_offset(self):
        source = air.kernel("""%k = zext i32 %i to i64
%p = getelementptr [4 x { ptr addrspace(1) }], ptr %many, i64 0, i64 %k, i32 0
%t = load ptr addrspace(1), ptr %p
%r0 = call <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1) %t, <2 x i32> zeroinitializer, i32 0, i32 1)""",
                            [], ['<4 x float>'], 'declare <4 x float> @air.read_texture_2d.v4f32(ptr addrspace(1), <2 x i32>, i32, i32)',
                            extra=[('ptr byval([4 x ptr addrspace(1)]) %many',
                                    '!"air.texture", !"air.location_index", i32 1, i32 4, !"air.read"')])
        nir, _ = lab.compile(air.assemble(source), lab.COMPUTE)
        self.assertEqual(slots(nir), [1])  # varying texture, absent sampler


class CompilerInterface(unittest.TestCase):
    def setUp(self):
        plugin = lab._compiler
        self.create = plugin.MTLCompilerCreate
        self.create.argtypes = [c.c_void_p, c.c_size_t]
        self.create.restype = c.c_void_p
        self.destroy = plugin.MTLCompilerDelete
        self.destroy.argtypes = [c.c_void_p]
        self.destroy.restype = None
        self.release = plugin.MTLCompilerReleaseReply
        self.release.argtypes = [c.c_void_p]
        self.release.restype = None
        self.build = plugin.MTLCompilerBuildRequestWithSerializedBitcode
        self.build.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t, c.c_uint32, c.c_void_p, c.c_size_t,
                               *([c.POINTER(c.c_void_p), c.POINTER(c.c_size_t)] * 3), c.POINTER(c.c_char_p)]
        self.build.restype = c.c_int
        self.bits = air.assemble(air.kernel('%r0 = add i32 %i, 77', [], ['i32']))

    def request(self, *, chip=0x44050001, size=None, stage=lab.COMPUTE, bits=None):
        plugin = self.create(c.byref(c.c_uint32(chip)), 4)
        self.assertTrue(plugin)
        self.addCleanup(self.destroy, plugin)
        key = lab.CompileKey(stage=stage, threads=(c.c_uint16 * 3)(8, 2, 1))
        args = [t() for t in [c.c_void_p, c.c_size_t] * 3]
        problem = c.c_char_p()
        data = self.bits if bits is None else bits
        rc = self.build(plugin, c.byref(key), c.sizeof(key) if size is None else size, 0, data, len(data),
                        *[c.byref(v) for v in args], c.byref(problem))
        self.addCleanup(self.release, plugin)
        if rc:
            self.assertFalse(any(v.value for v in args))
            self.assertTrue(problem.value)
            return problem.value
        self.assertFalse(problem.value)
        self.assertGreater(args[1].value, c.sizeof(lab.CompiledStage))
        header = lab.CompiledStage.from_buffer_copy(c.string_at(args[0], c.sizeof(lab.CompiledStage)))
        self.assertEqual(bytes(key), bytes(header.key))
        self.assertEqual(args[1].value, c.sizeof(header) + sum(header.codeBytes))
        self.assertEqual(header.arguments.writtenBuffers, 1)
        return None

    def test_key_and_reply(self):
        self.assertIsNone(self.request())
        self.assertIn(b'GPU', self.request(chip=0))
        self.assertIn(b'version', self.request(size=23))
        self.assertIn(b'version', self.request(size=24))  # preceding keys end after codedTextures
        self.assertIn(b'version', self.request(size=c.sizeof(lab.CompileKey)-1))
        self.assertIn(b'stage', self.request(stage=lab.VERTEX))
        self.assertIn(b'bitcode', self.request(bits=self.bits[:16]))


class RegisterBudget(unittest.TestCase):
    """Values across a barrier, after ed6fe82f and the dependency correction in 511603dd."""
    @staticmethod
    def program(barrier):
        before, after = ['%base = mul i32 %i, 7'], []
        for n in range(32):
            before.extend([f'%index{n} = add i32 %base, {n}', f'%wrap{n} = and i32 %index{n}, 63',
                           f'%ptr{n} = getelementptr <4 x i32>, ptr addrspace(1) %b0, i32 %wrap{n}',
                           f'%v{n} = load <4 x i32>, ptr addrspace(1) %ptr{n}'])
            total = 'zeroinitializer' if not n else f'%s{n-1}'
            after.extend([f'%mul{n} = mul <4 x i32> {total}, <i32 31, i32 31, i32 31, i32 31>',
                          f'%value{n} = xor <4 x i32> %v{n}, %next',
                          f'%s{n} = add <4 x i32> %mul{n}, %value{n}'])
        if barrier:
            before.append('call void @air.wg.barrier(i32 1, i32 1)')
        before.extend(['%off = add i32 %base, 33', '%idx = and i32 %off, 63',
                       '%where = getelementptr <4 x i32>, ptr addrspace(1) %b0, i32 %idx',
                       '%next = load <4 x i32>, ptr addrspace(1) %where'])
        return air.assemble(air.kernel('\n'.join(before+after).replace('%s31 =', '%r0 ='),
                                       ['<4 x i32>'], ['<4 x i32>'], 'declare void @air.wg.barrier(i32, i32)'))

    def test_open_and_fixed_groups(self):
        _, plain = lab.compile(self.program(False), lab.COMPUTE)
        self.assertEqual(plain.maxTotalThreads, 1024)
        code = self.program(True)
        nir, loose = lab.compile(code, lab.COMPUTE)
        self.assertGreaterEqual(loose.maxTotalThreads, 256)
        self.assertLess(loose.maxTotalThreads, 1024)
        for size in (768, 1024):
            _, exact = lab.compile(code, lab.COMPUTE, threads=(size, 1, 1))
            self.assertGreaterEqual(exact.maxTotalThreads, size)
            self.assertEqual(list(exact.key.threads), [size, 1, 1])
        values = [tuple((i+1)*x for x in (1, 3, 5, 7)) for i in range(64)]
        data = lab.Buffer(air.pack('<4 x i32>', values))
        out = lab.Buffer(bytes(16*64))
        record = lab.record(loose, lab.Heap(), {0: data.address, 1: out.address})
        lab.dispatch(nir, loose, record, (1, 1, 1), (64, 1, 1))
        for i, actual in enumerate(air.unpack('<4 x i32>', out.bytes(), unsigned=True)):
            expected = [0]*4
            next_value = values[(i*7+33) % 64]
            for n in range(32):
                row = values[(i*7+n) % 64]
                expected = [(v*31 + (a ^ b)) & 0xffffffff for v, a, b in zip(expected, row, next_value)]
            self.assertEqual(list(actual), expected)


class NumericRanges(unittest.TestCase):
    def test_workgroup_id(self):
        bound = lab._compiler.group_id_bound
        bound.argtypes, bound.restype = [c.c_uint], c.c_uint32
        for axis in range(3):
            with self.subTest(axis=axis):
                self.assertGreaterEqual(bound(axis), 65536)

    def test_wrapping_odd_add(self):
        from test_builtins import Builtins
        # The exact i5 program previously refused now works, including wraparound.
        got = Builtins().evaluate('%a = trunc i32 %x0 to i5\n%b = add i5 %a, 1\n%r0 = zext i5 %b to i32',
                                  ['i32'], ['i32'], [[1, 30, 31, -1, 32, 65]])
        self.assertEqual(got, [[2, 31, 0, 0, 1, 2]])


def private_accesses(bitcode):
    read = lab._compiler.private_accesses
    read.argtypes, read.restype = [c.c_char_p, c.c_size_t], c.c_int
    count = read(bitcode, len(bitcode))
    if count < 0:
        raise ValueError('machine-code reply was not a complete compute stage')
    return count


def selected_compute(bitcode, output=lab._nir):
    translate = lab._compiler.translate_selected
    translate.argtypes = lab._compiler.translate.argtypes
    translate.restype = lab._compiler.translate.restype
    key = lab.CompileKey(stage=lab.COMPUTE, samples=1, amplification=1)
    header, error = lab.CompiledStage(), c.create_string_buffer(512)
    size = translate(bitcode, len(bitcode), key, header, output, len(output), error)
    if size < 0:
        raise lab.Refused(error.value.decode())
    return output[:size], header


def compute_loops(nir):
    read = lab._compiler.compute_loops
    read.argtypes, read.restype = [c.c_char_p, c.c_size_t], c.c_int
    count = read(nir, len(nir))
    if count < 0:
        raise ValueError('expected one serialized compute stage')
    return count


class PrivateLoops(unittest.TestCase):
    def test_selected_reply_bounds(self):
        code = air.assemble(air.kernel('%r0 = add i32 %i, 77', [], ['i32']))
        nir, header = selected_compute(code)
        for size in (0, struct.calcsize('<Q') - 1, len(nir) - 1):
            with self.subTest(capacity=size):
                output = c.create_string_buffer(size)
                with self.assertRaisesRegex(lab.Refused, 'does not fit'):
                    selected_compute(code, output)
                self.assertEqual(output.raw, bytes(size))
        with self.assertRaisesRegex(lab.Refused, 'bitcode'):
            selected_compute(code[:16])
        exact, again = selected_compute(code, c.create_string_buffer(len(nir)))
        self.assertEqual(bytes(again), bytes(header))
        self.assertEqual(len(exact), len(nir))
        self.assertEqual(compute_loops(exact), 0)

    def check_selection(self, code, values, expected, *, original_loops, selected_loops):
        original, reference = lab.compile(code, lab.COMPUTE)
        selected, stage = selected_compute(code)
        self.assertEqual(bytes(stage), bytes(reference))
        for label, nir, header, loops in [('original', original, reference, original_loops),
                                          ('selected', selected, stage, selected_loops)]:
            with self.subTest(path=label, loops=loops):
                data = lab.Buffer(air.pack('i32', values))
                out = lab.Buffer(air.pack('i32', [-1] * len(expected)))
                record = lab.record(header, lab.Heap(), {0: data.address, 1: out.address})
                lab.dispatch(nir, header, record, (1, 1, 1), (len(expected), 1, 1))
                self.assertEqual(air.unpack('i32', out.bytes()), expected)
                self.assertEqual(compute_loops(nir), loops)

    def test_forced_unroll(self):
        # Fill and sum a private array in opposite orders. No value is a compile-time constant.
        source = air.kernel("""%a = alloca [256 x i32], align 16
br label %fill
fill:
%n = phi i32 [0, %0], [%next, %fill]
%p = getelementptr i32, ptr addrspace(1) %b0, i32 %n
%v = load i32, ptr addrspace(1) %p
%at = getelementptr [256 x i32], ptr %a, i32 0, i32 %n
store i32 %v, ptr %at
%next = add nuw nsw i32 %n, 1
%done = icmp eq i32 %next, 256
br i1 %done, label %sum, label %fill, !llvm.loop !90
sum:
%j = phi i32 [256, %fill], [%prev, %sum]
%acc = phi i32 [0, %fill], [%total, %sum]
%prev = add nsw i32 %j, -1
%q = getelementptr [256 x i32], ptr %a, i32 0, i32 %prev
%term = load i32, ptr %q
%total = add i32 %acc, %term
%more = icmp ne i32 %prev, 0
br i1 %more, label %sum, label %exit, !llvm.loop !91
exit:
%r0 = add i32 %total, 0""", ['i32'], ['i32'],
                            '!90 = distinct !{!90, !{!"llvm.loop.unroll.full"}}\n!91 = distinct !{!91, !{!"llvm.loop.unroll.full"}}')
        code = air.assemble(source)
        nir, stage = lab.compile(code, lab.COMPUTE)
        data = lab.Buffer(air.pack('i32', range(256)))
        out = lab.Buffer(bytes(4))
        lab.dispatch(nir, stage, lab.record(stage, lab.Heap(), {0: data.address, 1: out.address}), (1, 1, 1), (1, 1, 1))
        self.assertEqual(air.unpack('i32', out.bytes()), [32640])
        # For a reversal the long-lived values of the second loop would spill.
        # Do not replace the cheaper loop with a fully unrolled version.
        original = private_accesses(air.assemble(source.replace('unroll.full', 'unroll.disable')))
        self.assertEqual(original, 2)
        self.assertEqual(private_accesses(code), original)

        # A single final use does eliminate every access when the loop is unrolled.
        one = source[:source.index('sum:')] + """sum:
%q = getelementptr [256 x i32], ptr %a, i32 0, i32 255
%v2 = load i32, ptr %q
%r0 = add i32 %v2, %x0
""" + source[source.index('store i32 %r0'):]
        self.assertEqual(private_accesses(air.assemble(one.replace('unroll.full', 'unroll.disable'))), 2)
        self.assertEqual(private_accesses(air.assemble(one)), 0)
        nir, stage = lab.compile(air.assemble(one), lab.COMPUTE)
        lab.dispatch(nir, stage, lab.record(stage, lab.Heap(), {0: data.address, 1: out.address}), (1, 1, 1), (1, 1, 1))
        self.assertEqual(air.unpack('i32', out.bytes()), [255])

        # Each lane adds a different, nonzero input to the last element.
        values = [i * i - 17 for i in range(256)]
        last = [values[-1] + x for x in values[:4]]
        self.check_selection(code, values, [sum(values)] * len(last), original_loops=2, selected_loops=2)
        disabled = air.assemble(one.replace('unroll.full', 'unroll.disable'))
        self.check_selection(disabled, values, last, original_loops=1, selected_loops=1)
        self.check_selection(air.assemble(one), values, last, original_loops=1, selected_loops=0)


class PackedRead(unittest.TestCase):
    def test_word_in_three_halves(self):
        from test_memory import run
        body = """%a = alloca <3 x half>, align 8
%v = load <3 x half>, ptr addrspace(1) %b, align 4
store <3 x half> %v, ptr %a, align 8
%word = load i32, ptr %a, align 4
%o = getelementptr i32, ptr addrspace(1) %b, i32 2
store i32 %word, ptr addrspace(1) %o
"""
        words = [0x24003c00, 0x5a5a4000, 0]
        self.assertEqual(run(body, words), [words[0], words[1], words[0]])


class Addressing(unittest.TestCase):
    def test_signed_narrow_index(self):
        from test_memory import run
        # Both possible interpretations stay inside our fixture.
        for width in (5, 6, 7, 8):
            with self.subTest(width=width):
                body = f"""%i = load i32, ptr addrspace(1) %b
%small = trunc i32 %i to i{width}
%n = sext i{width} %small to i64
%prev = getelementptr i32, ptr addrspace(1) %b, i64 %n
%read = load i32, ptr addrspace(1) %prev
store i32 %read, ptr addrspace(1) %b
"""
                words = [73, -1, *range(2, 260)]
                self.assertEqual(run(body, words, at=1)[1], 73)

    tables = """%row = type { ptr addrspace(2), i32 }
@values = internal addrspace(2) constant [2 x i32] [i32 29, i32 37]
@rows = internal addrspace(2) constant %row { ptr addrspace(2) @values, i32 3 }
"""
    copy = 'declare void @llvm.memcpy.p0.p2.i64(ptr, ptr addrspace(2), i64, i1)\n'

    def test_member_across_phi(self):
        from test_memory import run
        body = """%pair = load %row, ptr addrspace(2) @rows
br label %again
again:
%which = phi ptr addrspace(2) [@values, %0], [%next, %again]
%i = phi i32 [0, %0], [%j, %again]
%next = extractvalue %row %pair, 0
%j = add i32 %i, 1
%repeat = icmp ult i32 %j, 2
br i1 %repeat, label %again, label %done
done:
%result = load i32, ptr addrspace(2) %which
store i32 %result, ptr addrspace(1) %b
"""
        self.assertEqual(run(body, [0], self.tables), [29])

    def test_first_copy_of_table_with_addresses_is_refused(self):
        from test_memory import compile
        body = """%local = alloca %row
call void @llvm.memcpy.p0.p2.i64(ptr %local, ptr addrspace(2) @rows, i64 16, i1 false)
store i32 1, ptr addrspace(1) %b
"""
        with self.assertRaisesRegex(lab.Refused, 'copy of a constant table with addresses'):
            compile(body, self.tables + self.copy)

    def test_unrelated_copy_is_independent(self):
        from test_memory import run
        body = """%pair = load %row, ptr addrspace(2) @rows
%id = extractvalue %row %pair, 1
%local = alloca [2 x i32]
call void @llvm.memcpy.p0.p2.i64(ptr %local, ptr addrspace(2) @values, i64 8, i1 false)
%v = load i32, ptr %local
%r = add i32 %v, %id
store i32 %r, ptr addrspace(1) %b
"""
        self.assertEqual(run(body, [0], self.tables + self.copy), [32])


class PackedVectors(unittest.TestCase):
    def test_three_of_four_words(self):
        from test_memory import run
        body = """%a = alloca <8 x half>, align 16
%v = load <8 x half>, ptr addrspace(1) %b, align 4
store <8 x half> %v, ptr %a, align 16
%words = load <3 x i32>, ptr %a, align 4
%last = extractelement <3 x i32> %words, i32 2
store i32 %last, ptr addrspace(1) %b
"""
        words = [0x24003c00, 0x5a5a4000, 0x4abc7856, 0x5c6c7f01]
        self.assertEqual(run(body, words), [words[2], *words[1:]])


class CornerOrder(unittest.TestCase):
    @staticmethod
    def shade(slot=None, perspective=True):
        args = [('<3 x float> %w', '!"air.barycentric_coord"' + ('' if perspective else ', !"air.no_perspective"'))]
        alpha = '1.0'
        if slot is not None:
            args.append(('float %t', varying(0, slot)))
            alpha = '%t'
        return fragment(f'''%v = shufflevector <3 x float> %w, <3 x float> undef, <4 x i32> <i32 0, i32 1, i32 2, i32 3>
%r = insertelement <4 x float> %v, float {alpha}, i32 3
ret <4 x float> %r''', args)

    def test_reserved_slots(self):
        for slot in (30, 31):
            with self.subTest(slot=slot), self.assertRaisesRegex(lab.Refused, 'barycentric'):
                lab.compile(air.assemble(self.shade(slot)), lab.FRAGMENT)

    def test_fragment_and_vertex(self):
        for perspective in (True, False):
            nir, shade = lab.compile(air.assemble(self.shade(29, perspective)), lab.FRAGMENT)
            self.assertGreater(shade.codeBytes[0], 0)
            self.assertEqual(list(shade.varyings), [0] * 30 + [1, 1])
            vertex = air.assemble(corners([('float', '1.0', 29)]))
            data, vert = lab.compile(vertex, lab.VERTEX, varyings=shade.varyings)
            self.assertGreater(vert.codeBytes[0], 0)
            self.assertEqual(list(vert.key.varyings), list(shade.varyings))
            regular, plain = lab.compile(vertex, lab.VERTEX)
            self.assertNotEqual(regular, data)
            self.assertNotEqual(bytes(plain.key), bytes(vert.key))

    def test_pixels_from_each_corner(self):
        probe = lab._compiler.corner_sample
        probe.argtypes = [c.c_char_p, c.c_size_t, c.c_uint32, c.POINTER(c.c_float), c.POINTER(c.c_float)]
        probe.restype = c.c_int
        for perspective in (True, False):
            fragment_nir, header = lab.compile(air.assemble(self.shade(perspective=perspective)), lab.FRAGMENT)
            vertex_nir, _ = lab.compile(air.assemble(corners()), lab.VERTEX, varyings=header.varyings)
            ids = []
            for vertex in (0x10001, 0x20001, 0x20002):
                result = (c.c_float * 4)()
                self.assertEqual(probe(vertex_nir, len(vertex_nir), vertex, None, result), 0)
                self.assertEqual(list(result), [vertex & 65535, vertex >> 16] * 2)
                ids.append(list(result[:2]))
            for order in ((0, 1, 2), (0, 2, 1)):
                for start in range(3):
                    vertices = order[start:] + order[:start]
                    inputs = ids[0] + sum((ids[i] for i in vertices), [])
                    for i in range(1, 9):
                        for j in range(1, 9 - i):
                            weights = [1 - (i + j) / 8, i / 8, j / 8]
                            by_id = dict(zip(order, weights))
                            raw = [by_id[v] for v in vertices]
                            sample = (c.c_float * 10)(*inputs, *raw[1:])
                            result = (c.c_float * 4)()
                            self.assertEqual(probe(fragment_nir, len(fragment_nir), 0, sample, result),
                                             1 if perspective else 2)
                            self.assertEqual(list(result), weights + [1.0], (order, start, i, j))

    def test_refuse_half_a_pair_and_colliding_vertex(self):
        vertex = air.assemble(corners())
        for pair in ([0, 1], [1, 0], [2, 2]):
            with self.assertRaisesRegex(lab.Refused, 'unsupported fragment inputs'):
                lab.compile(vertex, lab.VERTEX, varyings=[0] * 30 + pair)
        for slot in (30, 31):
            conflict = air.assemble(corners([('float', '1.0', slot)]))
            lab.compile(conflict, lab.VERTEX)
            with self.assertRaisesRegex(lab.Refused, 'barycentric'):
                lab.compile(conflict, lab.VERTEX, varyings=[0] * 30 + [1, 1])

    def test_tessellated_vertex_numbers(self):
        from test_stages import INTEGER, PATCH
        for n, kind in ((3, 'triangle'), (4, 'quad')):
            patch = PATCH.format(domain=f'<{3 if n == 3 else 2} x float>', name=kind)
            _, tess = lab.compile(air.assemble(patch), lab.VERTEX, tessellation=(n, INTEGER, 1, 0),
                                  varyings=[0] * 30 + [1, 1])
            self.assertTrue(all(tess.codeBytes))
            self.assertEqual(list(tess.key.varyings[-2:]), [1, 1])

    def test_two_interpolation_modes(self):
        shader = fragment('''%sum = fadd <3 x float> %a, %b
%v = shufflevector <3 x float> %sum, <3 x float> undef, <4 x i32> <i32 0, i32 1, i32 2, i32 3>
%r = insertelement <4 x float> %v, float 1.0, i32 3
ret <4 x float> %r''', [('<3 x float> %a', '!"air.barycentric_coord"'),
                       ('<3 x float> %b', '!"air.barycentric_coord", !"air.no_perspective"')])
        _, header = lab.compile(air.assemble(shader), lab.FRAGMENT)
        self.assertGreater(header.codeBytes[0], 0)
        self.assertEqual(list(header.varyings), [0] * 30 + [1, 1])

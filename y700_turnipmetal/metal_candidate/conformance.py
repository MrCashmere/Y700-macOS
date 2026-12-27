# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Additional AIR tests. Run alongside the staged tests/metal/compiler on the software Vulkan driver."""
import ctypes as c
import struct
import unittest

import air
import lab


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
        self.assertIn(b'stage', self.request(stage=lab.VERTEX))
        self.assertIn(b'bitcode', self.request(bits=self.bits[:16]))

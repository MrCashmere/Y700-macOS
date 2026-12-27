// SPDX-License-Identifier: BSD-2-Clause-Patent
// Test-only probe of the NIR serialized by tests/metal/compiler/translate.cpp.
// This object is never linked into the compiler plug-in.
#include "compiler/nir/nir.h"
#include "compiler/nir/nir_serialize.h"
#include "util/blob.h"
#include "shader_abi.h"
#include <cstddef>
#include <cstring>

static_assert(sizeof(shader::CompileKey) == 24 && offsetof(shader::CompileKey, threads) == 8 &&
              offsetof(shader::CompileKey, codedTextures) == 16);
static_assert(sizeof(shader::Arguments) == 64 && sizeof(shader::CompiledStage) == 512 &&
              offsetof(shader::CompiledStage, threadExecutionWidth) == 486 &&
              offsetof(shader::CompiledStage, maxTotalThreads) == 488 &&
              offsetof(shader::CompiledStage, codeBytes) == 500);
static_assert(shader::bitcodeVersion == 32023);

extern "C" __attribute__((visibility("default")))
int texture_slots(const void *stream, size_t size, uint8_t *out, size_t capacity) {
    uint64_t length;
    if (size < sizeof length) return -1;
    memcpy(&length, stream, sizeof length);
    if (length != size - sizeof length) return -1;
    static const nir_shader_compiler_options options{};
    blob_reader reader;
    blob_reader_init(&reader, static_cast<const uint8_t *>(stream) + sizeof length, length);
    nir_shader *s = nir_deserialize(nullptr, &options, &reader);
    int n = 0;
    // Apply the same slot analysis that ir3_nir.c runs on the compiled shader.
    nir_opt_non_uniform_access(s);
    nir_foreach_function_impl(impl, s) nir_foreach_block(block, impl) nir_foreach_instr(i, block) {
        if (i->type != nir_instr_type_tex) continue;
        if (size_t(n) == capacity) {
            ralloc_free(s);
            return -1;
        }
        auto *tex = nir_instr_as_tex(i);
        out[n++] = unsigned(tex->texture_non_uniform) | (unsigned(tex->sampler_non_uniform) << 1);
    }
    ralloc_free(s);
    return n;
}

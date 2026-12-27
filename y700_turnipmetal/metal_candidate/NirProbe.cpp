// SPDX-License-Identifier: BSD-2-Clause-Patent
// Test-only probe of the NIR serialized by tests/metal/compiler/translate.cpp.
// This object is never linked into the compiler plug-in.
#include "compiler/nir/nir.h"
#include "compiler/nir/nir_serialize.h"
#include "util/blob.h"
#include "shader_abi.h"
#include <cstddef>
#include <cstring>

static_assert(sizeof(shader::CompileKey) == 152 && offsetof(shader::CompileKey, threads) == 8 &&
              offsetof(shader::CompileKey, codedTextures) == 16 && offsetof(shader::CompileKey, varyings) == 24);
static_assert(sizeof(shader::Arguments) == 64 && sizeof(shader::CompiledStage) == 768 &&
              offsetof(shader::CompiledStage, threadExecutionWidth) == 614 &&
              offsetof(shader::CompiledStage, maxTotalThreads) == 616 &&
              offsetof(shader::CompiledStage, varyings) == 628 && offsetof(shader::CompiledStage, codeBytes) == 756);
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

#include "compiler/machine_code.h"

extern "C" __attribute__((visibility("default")))
uint32_t group_id_bound(unsigned axis) {
    static compiler::CodeGenerator gen;
    nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE, gen.options(), "threadgroup range");
    hash_table table;
    _mesa_pointer_hash_table_init(&table, nullptr);
    auto *id = nir_load_workgroup_id(&b);
    const uint32_t limit = nir_unsigned_upper_bound(b.shader, &table, nir_get_scalar(id, axis));
    _mesa_hash_table_fini(&table, nullptr);
    ralloc_free(b.shader);
    return limit;
}

#include "compiler/compiler.h"
#include "tu_descriptor_set.h"
#include "tu_shader.h"
#include "vk_alloc.h"

// Count the accesses of the selected machine code, not the unoptimised NIR
// returned independently by the software test bridge. The prefix matches
// tu_shader_cache_process_blob at the pinned Mesa revision.
extern "C" __attribute__((visibility("default")))
int private_accesses(const void *data, size_t size) {
    std::string error;
    auto worker = compiler::Compiler::create(error);
    if (!worker) return -1;
    shader::CompileKey key{.stage = shader::Stage::Compute};
    auto result = worker->compile({static_cast<const uint8_t *>(data), size}, key);
    if (result.index()) return -1;
    auto &reply = std::get<0>(result);
    if (reply.size() <= sizeof(shader::CompiledStage)) return -1;
    shader::CompiledStage header;
    memcpy(&header, reply.data(), sizeof header);
    if (header.codeBytes[0] != reply.size() - sizeof header || header.codeBytes[1] || header.codeBytes[2]) return -1;
    fd_dev_id id{};
    id.chip_id = shader::chipID;
    const auto info = fd_dev_info(&id);
    tu_compiler compiler{};
    tu_compiler_options options{};
    options.no_multi_pos = true;
    if (tu_compiler_init(&compiler, &id, &info, &options, info.props.max_sets - 1,
                         info.props.supports_double_threadsize, shader::ucheTrapBase, vk_default_allocator()) != VK_SUCCESS)
        return -1;
    blob_reader reader;
    blob_reader_init(&reader, reply.data() + sizeof header, header.codeBytes[0]);
    ir3_blob_read io{&reader, compiler.ir3};
    tu_shader shader{};
    io.bytes(&shader.const_state, sizeof shader.const_state);
    io.bytes(shader.dynamic_descriptor_sizes, sizeof shader.dynamic_descriptor_sizes);
    io.u32(shader.view_mask);
    io.u8(shader.active_desc_sets);
    io.boolean(shader.per_layer_viewport);
    io.variant(shader.variant);
    const auto &stats = shader.variant->info;
    const int count = reader.overrun ? -1 : int(stats.ldp_count + stats.stp_count);
    ralloc_free(const_cast<ir3_shader_variant *>(shader.variant));
    tu_compiler_finish(&compiler);
    return count;
}

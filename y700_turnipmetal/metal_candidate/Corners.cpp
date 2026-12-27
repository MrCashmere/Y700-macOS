// SPDX-License-Identifier: BSD-2-Clause-Patent
// Evaluate the compiled stage's own NIR with a known rasterizer sample.
// Input IDs, the order of corners and the two interpolants come from the test.
// The compiler's split, comparisons, swizzles and output stores stay intact.
#include "compiler/nir/nir_builder.h"
#include "compiler/nir/nir_serialize.h"
#include "util/blob.h"
#include "shader_abi.h"
#include <cstring>
#include <memory>

extern "C" __attribute__((visibility("default")))
int corner_sample(const void *stream, size_t size, uint32_t vertex, const float *sample, float *result) {
    uint64_t length;
    if (size < sizeof length) return -1;
    memcpy(&length, stream, sizeof length);
    if (length != size - sizeof length) return -1;
    static const nir_shader_compiler_options options{};
    blob_reader reader;
    blob_reader_init(&reader, static_cast<const uint8_t *>(stream) + sizeof length, length);
    std::unique_ptr<nir_shader, decltype(&ralloc_free)> stage(nir_deserialize(nullptr, &options, &reader), ralloc_free);
    auto *s = stage.get();
    const bool vs = s->info.stage == MESA_SHADER_VERTEX;
    if (!vs && s->info.stage != MESA_SHADER_FRAGMENT) return -2;
    const unsigned flat = VARYING_SLOT_VAR0 + shader::vertexNumberVarying;
    unsigned reads = 0;
    int interpolation = -1;
    nir_foreach_function_impl(impl, s) nir_foreach_block(block, impl) nir_foreach_instr_safe(i, block) {
        if (i->type != nir_instr_type_intrinsic) continue;
        auto *in = nir_instr_as_intrinsic(i);
        nir_builder b = nir_builder_at(nir_before_instr(i));
        nir_def *value;
        if (vs && in->intrinsic == nir_intrinsic_load_vertex_id) {
            value = nir_imm_int(&b, vertex);
        } else if (!vs && in->intrinsic == nir_intrinsic_load_barycentric_pixel) {
            interpolation = nir_intrinsic_interp_mode(in);
            value = nir_imm_vec2(&b, sample[8], sample[9]);
        } else if (!vs && in->intrinsic == nir_intrinsic_load_deref) {
            auto *d = nir_src_as_deref(in->src[0]);
            auto *v = nir_deref_instr_get_variable(d);
            if (!v || v->data.mode != nir_var_shader_in) continue;
            unsigned pair;
            if (v->data.location == flat && v->data.interpolation == INTERP_MODE_FLAT) pair = 0;
            else if (v->data.location == flat + 1 && v->data.interpolation == INTERP_MODE_EXPLICIT && v->data.per_vertex &&
                     d->deref_type == nir_deref_type_array && nir_src_is_const(d->arr.index) && nir_src_as_uint(d->arr.index) < 3)
                pair = 1 + nir_src_as_uint(d->arr.index);
            else return -3;
            reads |= 1u << pair;
            value = nir_imm_vec2(&b, sample[pair * 2], sample[pair * 2 + 1]);
        } else continue;
        nir_def_rewrite_uses(&in->def, value);
    }
    bool progress;
    do {
        progress = nir_opt_constant_folding(s);
        progress |= nir_opt_copy_prop(s);
        progress |= nir_opt_dce(s);
    } while (progress);
    unsigned outputs = 0;
    nir_foreach_function_impl(impl, s) nir_foreach_block(block, impl) nir_foreach_instr(i, block) {
        if (i->type != nir_instr_type_intrinsic) continue;
        auto *in = nir_instr_as_intrinsic(i);
        if (in->intrinsic != nir_intrinsic_store_deref) continue;
        auto *v = nir_deref_instr_get_variable(nir_src_as_deref(in->src[0]));
        if (!v || v->data.mode != nir_var_shader_out) continue;
        const unsigned slot = v->data.location;
        if (vs ? (slot != flat && slot != flat + 1) : (slot != FRAG_RESULT_DATA0)) continue;
        const unsigned offset = vs ? (slot - flat) * 2 : 0, count = vs ? 2 : 4;
        auto *constant = nir_src_as_const_value(in->src[1]);
        if (!constant || in->src[1].ssa->num_components != count || in->src[1].ssa->bit_size != 32) return -4;
        for (unsigned j = 0; j < count; ++j) result[offset+j] = constant[j].f32;
        outputs |= ((1u << count) - 1) << offset;
    }
    if (outputs != 15 || (!vs && reads != 15)) return -5;
    if (vs) return 0;
    return interpolation == INTERP_MODE_SMOOTH ? 1 : interpolation == INTERP_MODE_NOPERSPECTIVE ? 2 : -6;
}

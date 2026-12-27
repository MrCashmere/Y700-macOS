// SPDX-License-Identifier: BSD-2-Clause-Patent
// Origin: yzddmr6/onepluspad-2pro-macos 503fbf41e546e3d15db3ae9e8183eff815ae750b, tests/metal/compiler/translate.cpp
// Copyright (c) 2026 yzddmr6 and contributors.
#include "compiler/glsl_types.h"
#include "compiler/nir/nir_serialize.h"
#include "util/blob.h"
#include <cstdio>
#include <cstring>
#include <utility>

namespace {
struct Snapshot {
    blob bytes;
    Snapshot() { blob_init(&bytes); }
    Snapshot(Snapshot &&other) noexcept : Snapshot() { std::swap(bytes, other.bytes); }
    Snapshot &operator=(Snapshot &&other) noexcept {
        std::swap(bytes, other.bytes);
        return *this;
    }
    ~Snapshot() { blob_finish(&bytes); }
};
}  // namespace

#include "SelectedCompiler.inc"

// The software bridge consumes the compute NIR before Turnip-specific lowering.
extern "C" __attribute__((visibility("default")))
int64_t translate_selected(const void *bitcode, size_t size, const shader::CompileKey *key, shader::CompiledStage *stage,
                           void *nir, size_t capacity, char error[512]) try {
    if (key->stage != shader::Stage::Compute) throw compiler::Refusal("Expected a compute key");
    const std::span input(static_cast<const uint8_t *>(bitcode), size);
    compiler::Selection state;
    auto code = compiler::compileSelected(&state, input, *key);
    if (auto *why = std::get_if<std::string>(&code)) throw compiler::Refusal(*why);
    // Serialization must leave the original compiler's entire reply unchanged.
    std::string problem;
    auto original = compiler::Compiler::create(problem);
    if (!original) throw compiler::Refusal(problem);
    if (original->compile(input, *key) != code) throw compiler::Refusal("Different machine code with NIR capture");
    const auto &reply = std::get<0>(code);
    if (reply.size() <= sizeof *stage) throw compiler::Refusal("Missing compute code");
    shader::CompiledStage header;
    memcpy(&header, reply.data(), sizeof header);
    if (header.codeBytes[0] != reply.size() - sizeof header || header.codeBytes[1] || header.codeBytes[2])
        throw compiler::Refusal("Incomplete compute code");
    const auto &selected = state.selected.bytes;
    const uint64_t length = selected.size;
    if (!length || selected.out_of_memory) throw compiler::Refusal("Missing selected compute NIR");
    if (capacity < sizeof length || length > capacity - sizeof length) throw compiler::Refusal("The NIR does not fit");
    memcpy(nir, &length, sizeof length);
    memcpy(static_cast<uint8_t *>(nir) + sizeof length, selected.data, length);
    memcpy(stage, &header, sizeof header);
    return sizeof length + length;
} catch (const std::exception &e) {
    snprintf(error, 512, "%s", e.what());
    return -1;
}

// Inspect the exact length-prefixed stage passed to gpu_dispatch. The compiler
// that serialized it may already have released its reference to the GLSL types.
extern "C" __attribute__((visibility("default")))
int compute_loops(const void *stream, size_t size) {
    uint64_t length;
    if (size <= sizeof length) return -1;
    memcpy(&length, stream, sizeof length);
    if (length != size - sizeof length) return -1;
    static const nir_shader_compiler_options options{};
    glsl_type_singleton_init_or_ref();
    blob_reader reader;
    blob_reader_init(&reader, static_cast<const uint8_t *>(stream) + sizeof length, length);
    auto *s = nir_deserialize(nullptr, &options, &reader);
    int count = -1;
    if (!reader.overrun && reader.current == reader.end && s && s->info.stage == MESA_SHADER_COMPUTE) {
        count = 0;
        nir_foreach_function_impl(impl, s) nir_foreach_loop(loop, impl)
            count += nir_loop_has_back_edge(loop);
    }
    ralloc_free(s);
    glsl_type_singleton_decref();
    return count;
}

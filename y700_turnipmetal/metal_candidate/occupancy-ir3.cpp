// SPDX-License-Identifier: BSD-2-Clause-Patent
// CPU-only. Build nested divergent IR3 blocks, with a barrier after all joins.
// The fake TU entry points supply those variants to Metal's actual selection.
#include "compiler/machine_code.h"
#include "freedreno_common.h"
extern "C" {
#include "ir3/ir3.h"
}
#include "tu_descriptor_set.h"
#include "tu_shader.h"
#include "util/blob.h"
#include "util/log.h"
#include "util/u_math.h"
#include <cstdarg>
#include <cstdio>
#include <utility>
extern "C" {
#include "ir3/ir3_ra.h"
}
#include "WaveKey.inc"

static unsigned failures, refusals, attempts, freed;
static unsigned depth, registersUsed;
static bool barrier, spill, failFirst, doubleWidth;
static unsigned observedWaves, physicalWidth, stackSize, registerBudget;

static void expect(bool ok, const char *reason) {
    if (!ok) {
        if (failures < 10) fprintf(stderr, "FAIL %s (depth=%u, raw waves=%u)\n", reason, depth, observedWaves);
        ++failures;
    }
}

void mesa_log(enum mesa_log_level level, const char *, const char *format, ...) {
    assert(level == MESA_LOG_ERROR && strstr(format, "enough concurrent waves"));
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
    ++refusals;
}

struct Device {
    struct fd_dev_id id{.chip_id = shader::chipID};
    struct fd_dev_info info = *fd_dev_info_raw(&id);
    ir3_compiler ir3{};
    tu_compiler compiler{};
    Device() {
        // Use the real A830 setup statements, including the dual-dispatch branch.
        init(&ir3, nullptr, &id, &info, {});
        compiler.ir3 = &ir3;
        compiler.double_threadsize = info.props.supports_double_threadsize;
    }
    static void init(ir3_compiler *compiler, fd_device *dev, const fd_dev_id *dev_id,
                     const struct fd_dev_info *dev_info, ir3_compiler_options opts) {
        const auto *options = &opts;
#include "Device.inc"
    }
};

static void flow(ir3_shader_variant *v) {
    v->ir = ir3_create(v->compiler, v);
    std::vector<ir3_block *> blocks(2 * depth + 1);
    for (auto &b : blocks) {
        b = ir3_block_create(v->ir);
        list_addtail(&b->node, &v->ir->block_list);
    }
    for (unsigned i = 0; i < 2 * depth; ++i) {
        auto *block = blocks[i];
        block->successors[0] = blocks[i+1];
        ir3_block_add_predecessor(blocks[i+1], block);
        if (i < depth) {
            block->divergent_condition = true;
            block->successors[1] = blocks[2 * depth - i];
            ir3_block_add_predecessor(block->successors[1], block);
            ir3_instr_create_at_end(block, OPC_BR, 0, 0);
        } else {
            ir3_instr_create_at_end(block, OPC_JUMP, 0, 0);
        }
    }
    if (barrier) ir3_instr_create_at_end(blocks.back(), OPC_BAR, 0, 0);
    ir3_instr_create_at_end(blocks.back(), OPC_END, 0, 0);
    ir3_calc_reconvergence(v);
    assert(v->branchstack == depth);
}

nir_shader *nir_shader_clone(void *ctx, const nir_shader *src) {
    auto *copy = rzalloc(ctx, nir_shader);
    copy->info = src->info;
    return copy;
}

VkResult tu_compile_nir(tu_compiler *tc, nir_shader **nir, const tu_shader_key *keys, tu_pipeline_layout *,
                        const unsigned char *, bool, tu_shader **stages, nir_shader **, VkPipelineCreationFeedback *) {
    ++attempts;
    constexpr unsigned cs = MESA_SHADER_COMPUTE;
    auto *s = nir[cs];
    auto *v = rzalloc(nullptr, ir3_shader_variant);
    v->name = ralloc_strdup(v, "nested");
    v->compiler = tc->ir3;
    v->type = MESA_SHADER_COMPUTE;
    v->shader_options.real_wavesize = keys[cs].real_wavesize;
    v->shader_options.api_wavesize = keys[cs].api_wavesize;
    v->has_barrier = barrier;
    v->local_size_variable = s->info.workgroup_size_variable;
    std::ranges::copy(s->info.workgroup_size, v->local_size);
    v->mergedregs = v->compiler->mergedregs;
    v->shader = rzalloc(v, ir3_shader);
    v->shader->nir = s;
    s->info.uses_control_barrier = barrier;
    flow(v);
    registerBudget = ir3_ra_get_reg_file_limits(v).full / RA_FULL_VEC4_SIZE;
    v->shader->nir = nullptr;
    ralloc_free(s);
    v->inputs_count = 1;
    v->inputs[0].compmask = 1;
    const unsigned registerCount = spill && attempts == 1 ? 1 : registersUsed;
    assert(registerCount <= registerBudget);
    v->inputs[0].regid = regid(registerCount - 1, 0);
    ir3_collect_info(v);
    stackSize = ir3_shader_branchstack_hw(v);
    observedWaves = v->info.max_waves;
    physicalWidth = v->info.subgroup_size;
    doubleWidth = v->info.double_threadsize;
    // ir3_shader.c:521 and tu_shader.cc:3846-3862 refuse a zero-wave variant.
    if (!observedWaves || (failFirst && attempts == 1)) {
        ralloc_free(v);
        return VK_ERROR_UNKNOWN;
    }
    if (spill && attempts == 1) v->info.ldp_count = 1;
    auto *tu = new tu_shader{};
    tu->variant = v;
    stages[cs] = tu;
    return VK_SUCCESS;
}

void tu_shader_write(tu_shader *s, blob *b) { blob_write_uint32(b, s->variant->info.max_waves); }
void tu_shader_free(tu_shader *s, const VkAllocationCallbacks *) {
    ralloc_free(const_cast<ir3_shader_variant *>(s->variant));
    delete s;
    ++freed;
}

namespace compiler {
#include "Compiled.inc"

static unsigned selectVariant(::Device *state, unsigned maxTotalThreads, shader::CompiledStage &stage,
                              std::vector<uint8_t> &code, const shader::CompileKey &key) {
    auto &compiler = state->compiler;
    nir_shader *nir[MESA_SHADER_STAGES]{};
    tu_shader_key keys[MESA_SHADER_STAGES]{};
    auto *input = nir[MESA_SHADER_COMPUTE] = rzalloc(nullptr, nir_shader);
    auto &info = input->info;
    struct { uint16_t threads[3]; } entry{};
#include "Shape.inc"
    tu_shader_key_subgroup_size(&keys[MESA_SHADER_COMPUTE], false, false, nullptr, &compiler);
#include "Choose.inc"
}
} // namespace compiler

static unsigned generate(Device &dev, unsigned cap = 0, unsigned fixed = 0, unsigned executionWidth = 0) {
    attempts = freed = 0;
    shader::CompiledStage stage{};
    stage.threadExecutionWidth = executionWidth;
    std::vector<uint8_t> bytes;
    shader::CompileKey key{.stage = shader::Stage::Compute};
    if (fixed) {
        key.threads[0] = fixed;
        key.threads[1] = key.threads[2] = 1;
    }
    unsigned accesses = compiler::selectVariant(&dev, cap, stage, bytes, key);
    assert(stage.codeBytes[0] == sizeof(uint32_t) && stage.codeBytes[0] == bytes.size());
    assert(freed == attempts - unsigned(failFirst));
    assert(accesses == 0);
    return stage.maxTotalThreads;
}

// Use IR3's forward allocation for every size. No duplicate rounding formula.
static unsigned requiredWaves(Device &dev, unsigned threads) {
    ir3_shader_variant exact{};
    exact.type = MESA_SHADER_COMPUTE;
    exact.compiler = &dev.ir3;
    exact.local_size[0] = threads;
    exact.local_size[1] = exact.local_size[2] = 1;
    return ir3_get_waves_per_wg(&exact, doubleWidth);
}

static unsigned largest(Device &dev, unsigned cap) {
    unsigned result = 0;
    for (unsigned n = 1; n <= cap; ++n) {
        if (requiredWaves(dev, n) <= observedWaves) {
            assert(n == result + 1);
            result = n;
        }
    }
    return result;
}

// Supply a real nested-branch result for a full encoder dispatch. An exact
// group that IR3 cannot schedule must reach the driver's ordinary refusal.
unsigned residentThreads(const shader::CompileKey &key) {
    Device dev;
    depth = 33;
    registersUsed = 1;
    barrier = true;
    attempts = freed = 0;
    shader::CompiledStage stage{};
    std::vector<uint8_t> bytes;
    try {
        compiler::selectVariant(&dev, 0, stage, bytes, key);
        return stage.maxTotalThreads;
    } catch (const compiler::Refusal &) {
        assert(!observedWaves && !freed && attempts == 1);
        return 0;
    }
}

int ir3Checks() {
    Device device;
    depth = 33; // Nested test branches, not a device limit.
    registersUsed = 1;
    barrier = true;
    unsigned reported = generate(device);
    unsigned feasible = largest(device, shader::mostThreads);
    const unsigned baseRegisters = registerBudget;
    printf("branchstack=%u, aligned=%u, pool=%u, granularity=%d, physical width=%u, waves=%u, Metal=%u, feasible=%u\n",
           depth, stackSize, device.ir3.branchstack_size, device.info.wave_granularity, physicalWidth, observedWaves, reported, feasible);
    printf("waves for 896/897/960: %u/%u/%u\n", requiredWaves(device, 896), requiredWaves(device, 897), requiredWaves(device, 960));
    assert(observedWaves == 15 && feasible == 896 && physicalWidth == 64);
    expect(reported == feasible, "raw odd wave must not be offered as a complete wave pair");
    expect(generate(device, 0, 0, compiler::simdgroupThreads) == feasible, "physical width, not Metal's split width");
    expect(generate(device, 895) == 895, "preserve the lower, non-aligned AIR cap");
    expect(generate(device, 897) == feasible, "one thread beyond the last complete wave pair");
    expect(generate(device, 960) == feasible, "an explicit cap does not create another pair");
    expect(generate(device, 0, feasible) == feasible, "exact last fitting group");
    for (unsigned n : {897u, 960u}) {
        try {
            generate(device, 0, n);
            expect(false, "IR3 accepted a fixed oversubscribed group");
        } catch (const compiler::Refusal &) {
            expect(!observedWaves && !freed && attempts == 1, "invalid fixed variant reached serialization");
        }
    }
    expect(refusals == 2, "both exact sizes must be refused by IR3");
    barrier = false;
    expect(generate(device) == shader::mostThreads, "a barrier-free group need not be resident as a whole");
    expect(generate(device, 911) == 911, "barrier-free AIR limit");
    barrier = true;
    spill = true;
    expect(generate(device) == feasible && attempts == 2, "second compile after a spill");
    spill = false;
    failFirst = true;
    expect(generate(device) == feasible && attempts == 2, "second compile after failure");
    failFirst = false;
    depth = 0;
    registersUsed = 32; // A register-heavy second compilation, not a capacity constant.
    spill = true;
    unsigned registerCap = generate(device);
    expect(registerCap == largest(device, shader::mostThreads) && observedWaves < device.info.max_waves,
           "register-limited second variant");
    spill = false;
    printf("Register limits from IR3: default=%u, after spill=%u, register-limited cap=%u\n",
           baseRegisters, registerBudget, registerCap);
    const unsigned roomyRegisters = registerBudget;
    unsigned cases = 0, odd = 0;
    for (depth = 0; depth <= device.ir3.max_branchstack; ++depth) {
        for (registersUsed = 1; registersUsed <= baseRegisters; ++registersUsed) {
            unsigned limit = generate(device);
            expect(limit == largest(device, shader::mostThreads), "wrong resident group limit");
            ++cases;
            odd += observedWaves % device.info.wave_granularity != 0;
        }
    }
    unsigned roomyCases = 0;
    spill = true;
    for (depth = 0; depth <= device.ir3.max_branchstack; ++depth) {
        for (registersUsed = baseRegisters + 1; registersUsed <= roomyRegisters; ++registersUsed) {
            unsigned limit = generate(device);
            expect(attempts == 2 && limit == largest(device, shader::mostThreads), "wrong second variant limit");
            ++roomyCases;
        }
    }
    printf("Additional register-heavy second variants=%u\n", roomyCases);
    printf("IR3 sweep=%u, partial units=%u, expected fixed refusals=%u, failures=%u\n", cases, odd, refusals, failures);
    return failures != 0;
}

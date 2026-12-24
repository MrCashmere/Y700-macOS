
#include <metal_stdlib>
using namespace metal;

struct ComputeParams {
    half scale;
    half bias;
    uint count;
};

kernel void a830_compute_fp16_fma(
    device const half4 *src [[buffer(0)]],
    device half4 *dst [[buffer(1)]],
    constant ComputeParams &params [[buffer(2)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.count) return;
    half4 v = src[gid];
    half4 acc = fma(v, half4(params.scale), half4(params.bias));
    acc = fma(acc, half4(half(1.25h)), half4(half(-0.125h)));
    dst[gid] = acc;
}

kernel void a830_compute_shared_subgroup(
    device const float *src [[buffer(0)]],
    device float *dst [[buffer(1)]],
    uint gid [[thread_position_in_grid]],
    uint lid [[thread_position_in_threadgroup]],
    uint tg_id [[threadgroup_position_in_grid]])
{
    threadgroup float scratch[64];
    float val = src[gid];
    float sg = simd_sum(val);
    scratch[lid] = sg;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (lid == 0u) {
        dst[tg_id] = scratch[0] + scratch[32];
    }
}

struct VertexIn {
    float4 position [[attribute(0)]];
    float2 uv       [[attribute(1)]];
    float4 color    [[attribute(2)]];
};

struct VertexOut {
    float4 position [[position]];
    float2 uv;
    float4 color;
    uint   material_id [[flat]];
};

struct Uniforms {
    float4x4 mvp;
    float4 tint;
};

vertex VertexOut a830_vertex_lit(
    VertexIn in [[stage_in]],
    constant Uniforms &u [[buffer(0)]],
    uint vid [[vertex_id]],
    uint iid [[instance_id]])
{
    VertexOut out;
    out.position = u.mvp * in.position;
    out.uv = in.uv;
    out.color = in.color * u.tint;
    out.material_id = (vid ^ iid) & 7u;
    return out;
}

constexpr sampler kLinearClamp(
    coord::normalized,
    address::clamp_to_edge,
    filter::linear);

fragment half4 a830_fragment_lit(
    VertexOut in [[stage_in]],
    texture2d<half> tex [[texture(0)]])
{
    half4 sampled = tex.sample(kLinearClamp, in.uv);
    half4 col = half4(in.color);
    half boost = (in.material_id == 0u) ? half(1.0h) : half(0.75h);
    half screen_w = half(in.position.x * 0.0005f);
    return fma(sampled, col * boost, half4(screen_w, half(0.0h), half(0.0h), half(0.0h)));
}

constant float4 kLutWeights[16] = {
    float4(0.11f, 0.22f, 0.33f, 1.0f), float4(0.21f, 0.32f, 0.43f, 1.0f),
    float4(0.31f, 0.42f, 0.53f, 1.0f), float4(0.41f, 0.52f, 0.63f, 1.0f),
    float4(0.51f, 0.62f, 0.73f, 1.0f), float4(0.61f, 0.72f, 0.83f, 1.0f),
    float4(0.71f, 0.82f, 0.93f, 1.0f), float4(0.81f, 0.92f, 0.13f, 1.0f),
    float4(0.91f, 0.12f, 0.23f, 1.0f), float4(0.15f, 0.25f, 0.35f, 1.0f),
    float4(0.25f, 0.35f, 0.45f, 1.0f), float4(0.35f, 0.45f, 0.55f, 1.0f),
    float4(0.45f, 0.55f, 0.65f, 1.0f), float4(0.55f, 0.65f, 0.75f, 1.0f),
    float4(0.65f, 0.75f, 0.85f, 1.0f), float4(0.75f, 0.85f, 0.95f, 1.0f),
};

fragment float4 a830_fragment_const_lut(
    VertexOut in [[stage_in]],
    constant uint &idx [[buffer(0)]])
{
    uint i = (idx + in.material_id) & 15u;
    uint j = (i + 7u) & 15u;
    return kLutWeights[i] * in.color + kLutWeights[j];
}

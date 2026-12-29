cbuffer C : register(b0) { float2 screen; float alpha; float pad; };
Texture2D tex : register(t0);
SamplerState smp : register(s0);

struct VI { float2 p : POSITION; float2 uv : TEXCOORD; };
struct VO { float4 pos : SV_POSITION; float2 uv : TEXCOORD; };

VO vs_main(VI i) {
    VO o;
    o.pos = float4(i.p.x / screen.x * 2 - 1, 1 - i.p.y / screen.y * 2, 0, 1);
    o.uv = i.uv;
    return o;
}

float4 ps_main(VO i) : SV_TARGET {
    return tex.Sample(smp, i.uv) * alpha;
}

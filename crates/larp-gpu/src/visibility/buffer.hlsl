// Single-sample triangle lists. Clear ID to zero. Range must fit in uint.
struct Vertex { float4 clip; float4 previous; float4 uv; float4 normal; };
struct Triangle { uint3 indices; uint material; };
struct Material { float4 tint; float cutoff; uint layer; float2 pad; };
StructuredBuffer<Vertex> vertices : register(t0);
StructuredBuffer<Triangle> triangles : register(t1);
StructuredBuffer<Material> materials : register(t2);
Texture2DArray<float4> albedo : register(t3);
SamplerState linearWrap : register(s0);
Texture2D<uint> ids : register(t4);
cbuffer View : register(b0) { float2 extent; uint firstTriangle; uint triangleCount; };
struct Varying {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 previous : TEXCOORD2;
    nointerpolation uint id : TEXCOORD3;
};
Varying Raster(uint index : SV_VertexID) {
    uint id = firstTriangle + index / 3;
    Vertex v = vertices[triangles[id].indices[index % 3]];
    Varying o;
    o.position = v.clip;
    o.previous = v.previous;
    o.uv = v.uv.xy;
    o.normal = v.normal.xyz;
    o.id = id;
    return o;
}
uint Visibility(Varying i) : SV_Target {
    Material m = materials[triangles[i.id].material];
    float2 dx = ddx_fine(i.uv), dy = ddy_fine(i.uv);
    [branch] if (m.cutoff > 0)
        clip(albedo.SampleGrad(linearWrap,float3(i.uv,m.layer),dx,dy).a * m.tint.a - m.cutoff);
    return i.id + 1;
}
struct Targets { float4 color : SV_Target0; float4 normal : SV_Target1; float2 motion : SV_Target2; };
float2 ndc(float2 p) { return p * float2(2,-2) / extent + float2(-1,1); }
Targets shade(float4 texel, float3 n, float4 prev, float2 p) {
    Targets o;
    o.color = texel;
    o.normal = float4(normalize(n),1);
    o.motion = ndc(p) - prev.xy / prev.w;
    return o;
}
Targets Reference(Varying i) {
    Material m = materials[triangles[i.id].material];
    float4 t = albedo.SampleGrad(linearWrap,float3(i.uv,m.layer),ddx_fine(i.uv),ddy_fine(i.uv))*m.tint;
    if (m.cutoff>0) clip(t.a-m.cutoff);
    return shade(t,i.normal,i.previous,i.position.xy);
}
// Homogeneous edge equations avoid dividing by clip.w for clipped vertices.
float3 weights(float3 a,float3 b,float3 c,float2 p) {
    float3 q = float3(ndc(p),1);
    float3 w = float3(dot(a,q),dot(b,q),dot(c,q));
    return w / (w.x+w.y+w.z);
}
RWTexture2D<float4> colors : register(u0);
RWTexture2D<float4> normals : register(u1);
RWTexture2D<float2> motions : register(u2);
[numthreads(8,8,1)]
void Resolve(uint3 tid : SV_DispatchThreadID) {
    uint2 xy = tid.xy;
    if (any(xy >= uint2(extent))) return;
    uint id = ids[xy]-1;
    if (id >= triangleCount) return;
    Triangle t = triangles[id];
    Vertex a = vertices[t.indices.x], b = vertices[t.indices.y], c = vertices[t.indices.z];
    float3 e0 = cross(b.clip.xyw,c.clip.xyw);
    float3 e1 = cross(c.clip.xyw,a.clip.xyw);
    float3 e2 = cross(a.clip.xyw,b.clip.xyw);
    float2 p = float2(xy)+0.5;
    float3 w = weights(e0,e1,e2,p);
    float2x3 uvMatrix = transpose(float3x2(a.uv.xy,b.uv.xy,c.uv.xy));
    float2 uv = mul(uvMatrix,w);
    // Evaluate the same primitive at quad neighbours, even across a silhouette.
    float2 dir = 1.0 - 2.0 * float2(xy & 1);
    float2 dx = (mul(uvMatrix,weights(e0,e1,e2,p+float2(dir.x,0)))-uv)*dir.x;
    float2 dy = (mul(uvMatrix,weights(e0,e1,e2,p+float2(0,dir.y)))-uv)*dir.y;
    Material m = materials[t.material];
    float4 texel = albedo.SampleGrad(linearWrap,float3(uv,m.layer),dx,dy)*m.tint;
    Targets o = shade(texel,w.x*a.normal.xyz+w.y*b.normal.xyz+w.z*c.normal.xyz,
                      w.x*a.previous+w.y*b.previous+w.z*c.previous,p);
    colors[xy]=o.color;
    normals[xy]=o.normal;
    motions[xy]=o.motion;
}
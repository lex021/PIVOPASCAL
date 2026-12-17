float4 VS(uint v:SV_VertexID):SV_Position {
    float2 p=float2((v%3)==1?3:-1,(v%3)==2?3:-1);
    return float4(p,0.5,1);
}
uint IDs(float4 p:SV_Position,uint id:SV_PrimitiveID):SV_Target {
    if(id==1 && p.x<32) discard;
    return id+1;
}
float4 Shade(float4 p:SV_Position,uint id:SV_PrimitiveID):SV_Target {
    Texture2D<uint> data=ResourceDescriptorHeap[606785];
    if(data.Load(int3(p.xy,0))!=id+1) discard;
    return id==0?float4(1,0,0,1):float4(0,1,0,1);
}
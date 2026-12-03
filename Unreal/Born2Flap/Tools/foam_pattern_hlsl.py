"""Non-tiling cellular foam; callers supply coordinates q and receive lace."""
CELLULAR_FOAM = '''
float2 cell=floor(q), local=frac(q);
float nearest=100, second=100;
for(int yy=-1;yy<=1;++yy) for(int xx=-1;xx<=1;++xx)
{
    float2 id=cell+float2(xx,yy);
    float2 hash=frac(sin(float2(dot(id,float2(127.1,311.7)),dot(id,float2(269.5,183.3))))*43758.5453);
    float2 delta=float2(xx,yy)+0.15+0.7*hash-local;
    float distance=dot(delta,delta);
    second=min(second,max(nearest,distance));
    nearest=min(nearest,distance);
}
float wall=1-smoothstep(.025,.16,sqrt(second)-sqrt(nearest));
float micro=frac(sin(dot(floor(q*7.31),float2(91.17,47.73)))*15731.743);
float lace=saturate(wall*.78+.22*smoothstep(.5,.94,micro));
'''

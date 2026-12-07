// Shared by the visible curl, Niagara breaking source and foam projection.
// Units: centimetres, seconds. z is relative to the Gerstner ocean surface.
struct B2FSurfProfile
{
    float Ground(float X,float D)
    {
        float dune=max(20,40+50*sin(X*.00029+1.2)+30*sin(X*.00091+4.1)
            +15*sin(X*.0023+.7)+8*sin(X*.0047+2.9));
        if(D<0) return dune*saturate(-D/2500)-50*pow(saturate((D+2500)/2500),2);
        return max(-300,-50-.04*D);
    }
    // Leading edge, coverage envelope, and normalized swash age. The same
    // front drives geometry, secondary foam and the sand's inundation history.
    float3 Runup(float X,float T,float Wave)
    {
        float phase=frac((T*640+Wave*2200+160*sin(X*.0005)-5300)/6600)*6600;
        float u=saturate(phase/2900);
        // Fast arrival, long drainage: the same sheet remains alive through
        // the next offshore cycle instead of snapping off at the phase wrap.
        float angle=u<.32 ? u/.32*1.5707963 : 1.5707963+(u-.32)/.68*1.5707963;
        float reach=800-2000*sin(angle);
        reach+=90*sin(X*.0021+Wave*2.3)*sin(u*3.141593);
        float active=smoothstep(0,.065,u)*(1-smoothstep(.78,.94,u));
        return float3(reach,active,u);
    }
    float Coverage(float X,float T,float Wave)
    {
        float phase=frac((T*640+Wave*2200+160*sin(X*.0005))/6600)*6600;
        float3 r=Runup(X,T,Wave);
        // Retiring wash owns this slot across the cycle wrap. Its final
        // geometry reset occurs at phase 1600, inside a fully invisible gap.
        if(phase<1600) return r.y;
        float front=6100-phase;
        float incoming=(1-smoothstep(3400,6100,front))*smoothstep(-500,350,front);
        incoming*=smoothstep(1800,2200,phase);
        return max(incoming,phase>=5300?r.y:0);
    }
    float WetHistory(float X,float D,float T)
    {
        float wet=0;
        // Three analytic most-recent run-up peaks replace sixty historical
        // samples per shaded sand pixel. Include the current front as it arrives.
        for(int w=0;w<3;++w)
        {
            float phase=frac((T*640+w*2200+160*sin(X*.0005)-5300)/6600)*6600;
            float sincePeak=frac((phase-.32*2900)/6600)*6600/640;
            float peak=-1200+90*sin(X*.0021+w*2.3)*sin(.32*3.141593);
            wet=max(wet,smoothstep(-120,100,D-peak)*exp(-sincePeak/18));
            float3 r=Runup(X,T,float(w));
            wet=max(wet,smoothstep(-120,100,D-r.x)*r.y);
        }
        return saturate(wet);
    }
    float3 Sample(float X,float T,float Wave,float V,float Strength)
    {
        float Front=6100-fmod(T*640+Wave*2200+160*sin(X*.0005),6600);
        float Growth=1-smoothstep(3400,6100,Front);
        float Collapse=smoothstep(-500,350,Front);
        float BuildUp=1-smoothstep(300,2400,Front);
        float Curl=(1-smoothstep(1600,3000,Front))*Collapse;
        float Crest=.60*sin(X*.0027+Wave*2.4+T*.4)*sin(X*.0041-Wave*1.7+T*.6)
            +.28*sin(X*.0091+Wave*.9-T*.5)*sin(X*.0067+Wave*3.3+T*.8)
            +.12*sin(X*.017+Wave*4.1+T*1.1)*sin(X*.021-Wave*2.2-T*1.3);
        float Claw=.55*sin(X*.0037+Wave*1.9+T*.85)*sin(X*.0071-Wave*3.5-T*1.4)
            +.30*sin(X*.012+Wave*2.7+T*1.6)*sin(X*.017-Wave*4.9-T*2.1)
            +.15*sin(X*.024+Wave*5.3-T*2.6)*sin(X*.029+Wave*1.2+T*3.0);
        float Jag=BuildUp*(.60*sin(X*.0041+Wave*5.1+T*.7)*sin(X*.0069-Wave*2.3-T*.6)
            +.30*sin(X*.0113+Wave*1.7+T*1.2)*sin(X*.0151-Wave*4.4-T*.9)
            +.10*sin(X*.0217-Wave*2.9+T*1.7)*sin(X*.0289+Wave*5.6-T*1.4));
        float H=(100+(30+60*BuildUp)*Crest)*Growth*Collapse*Strength;
        float Y,Z;
        if(V<.6) {float Q=V/.6; Y=Front+650*(1-Q); Z=H*sin(Q*1.5707963);}
        else {
            float Q=(V-.6)/.4;
            Y=Front+lerp(-350*Q,-145*sin(Q*4.3982297),Curl)
                +240*Jag*Q*Q+120*BuildUp*Curl*Claw*Q*Q;
            Z=lerp(H*(1-Q),H-95*(1-cos(Q*4.3982297)),Curl)
                +70*abs(Claw)*BuildUp*Curl*Q+55*abs(Jag)*Q*BuildUp;
        }
        float3 r=Runup(X,T,Wave);
        float phase=frac((T*640+Wave*2200+160*sin(X*.0005))/6600)*6600;
        // Never lerp a visible retiring sheet back across the sea. Hold its
        // beach geometry until hidden, then reset directly to the offshore slot.
        float flatten=phase<1600?1:1-smoothstep(100,800,Front);
        float washY=r.x+(1-V)*1400;
        float thickness=2+12*sin(V*3.141593)*r.y;
        float washZ=max(0,Ground(X,washY)+50)+thickness;
        Y=lerp(Y,washY,flatten);
        Z=lerp(max(-20,Z)+2,washZ,flatten);
        return float3(Y,Z,Growth*Collapse*Curl*Strength*(1-flatten));
    }
};
B2FSurfProfile Surf;

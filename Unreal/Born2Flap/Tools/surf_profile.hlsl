// Shared by the visible curl, Niagara breaking source and foam projection.
// Units: centimetres, seconds. z is relative to the Gerstner ocean surface.
struct B2FSurfProfile
{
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
        return float3(Y,max(-20,Z)+2,Growth*Collapse*Curl*Strength);
    }
};
B2FSurfProfile Surf;

// Scalar source shared by C++ and GLSL. Offsets are in float elements.
// Five RGB planes: exposure, scratch A/B, deposited density residual, flare.
float sat(float x){ return x>0.f ? min(x,1.f) : 0.f; }
float linearize(float x){
    x=sat(x);
    return x<=.04045f ? x/12.92f : pow((x+.055f)/1.055f,2.4f);
}
float encode(float x){
    x=sat(x);
    return x<=.0031308f ? 12.92f*x : 1.055f*pow(x,1.f/2.4f)-.055f;
}
// MurmurHash3 finalizer.
uint scramble(uint a){
    a^=a>>16; a*=0x85ebca6bu; a^=a>>13; a*=0xc2b2ae35u; return a^(a>>16);
}
// Inverse Poisson CDF at low occupancies. Continuity-corrected normal
// approximation with leading skew correction for dense crystal populations.
float draw(float rate,uint bits){
    if(rate<10.f){
        float u=(float(bits>>9)+.5f)/8388608.f;
        float mass=exp(-rate),cdf=mass;
        int k=0;
        while(u>cdf && k<40){
            ++k;
            mass*=rate/float(k); cdf+=mass;
        }
        return float(k);
    }
    float z=buf[p.normal+int(bits>>20)];
    return max(0.f,floor(rate+sqrt(rate)*z+(z*z-1.f)/6.f+.5f));
}
int curveIndex(float x){ return p.curve+int(sqrt(sat(x))*4095.f+.5f)*9; }
float luma(int j){return .2126f*buf[j]+.7152f*buf[j+1]+.0722f*buf[j+2];}
void grade(int j,float r,float g,float b){
    r=sat(r);g=sat(g);b=sat(b);
    if(p.mixStock<=0.f){buf[j]=r;buf[j+1]=g;buf[j+2]=b;return;}
    int n=p.edge;
    float scale=float(n-1);
    float x=r*scale,y=g*scale,z=b*scale;
    int ix=min(int(x),n-2),iy=min(int(y),n-2),iz=min(int(z),n-2);
    x-=float(ix); y-=float(iy); z-=float(iz);
    int base=p.lut+3*(ix+n*(iy+n*iz)),dy=3*n,dz=dy*n;
    for(int c=0;c<3;++c){
        int k=base+c;
        float a=mix(mix(buf[k],buf[k+3],x),mix(buf[k+dy],buf[k+dy+3],x),y);
        k+=dz;
        float d=mix(mix(buf[k],buf[k+3],x),mix(buf[k+dy],buf[k+dy+3],x),y);
        buf[j+c]=mix(c==0?r:(c==1?g:b),mix(a,d,z),p.mixStock);
    }
}
void pixel(int i){
    int j=i*3,N=p.w*p.h*3;
    int x=i%p.w,y=i/p.w;
    if(p.op==8){grade(j,buf[j],buf[j+1],buf[j+2]);return;}
    if(p.op==0){
        for(int c=0;c<3;++c){
            float v=linearize(buf[j+c]);
            buf[j+c]=v;buf[3*N+j+c]=0.f;buf[4*N+j+c]=0.f;
            // Halation source: fourth power of linear light weights bright areas.
            // Threshold and clip boost are off by default, leaving the 0.4.0 source unchanged.
            float s=p.threshold>0.f ? max(0.f,v-p.threshold)/(1.f-p.threshold) : v;
            float v2=s*s;
            buf[N+j+c]=v2*v2;
            if(p.clip>0.f){ float k=sat(5.f*v-4.f); buf[N+j+c]*=1.f+p.clip*k*k; }
        }
        return;
    }
    if(p.op==1 || p.op==2){
        int pos=p.op==1?x:y, endPos=(p.op==1?p.w:p.h)-1;
        int stride=p.op==1?3:3*p.w;
        for(int c=0;c<p.layers;++c){
            int k=p.source*N+j+c;
            float v=buf[k]*buf[p.weights];
            for(int t=1;t<=p.radius;++t)
                v+=buf[p.weights+t]*(buf[k-min(t,pos)*stride]+buf[k+min(t,endPos-pos)*stride]);
            if(p.op==1) buf[p.target*N+j+c]=v;
            else buf[p.target*N+j+c]+=v*p.gain;
        }
        return;
    }
    if(p.op==3){
        // Add only light scattered in from brighter surroundings (spread minus own source).
        for(int c=0;c<3;++c){
            float absorption=c==0?p.red:(c==1?p.green:p.blue);
            buf[j+c]=sat(buf[j+c]+absorption*max(0.f,buf[4*N+j+c]-buf[N+j+c]));
        }
        return;
    }
    if(p.op==4){
        uint key=scramble(p.seed^scramble(p.frame+0xace21u));
        key=scramble(key^uint(p.x0+x));key=scramble(key^uint(p.y0+y));
        for(int c=0;c<p.layers;++c){
            int idx=curveIndex(p.layers==1?luma(j):buf[j+c]);
            float d=0.f;
            for(int k=p.lo;k<p.hi;++k){
                float mu=buf[idx+k];
                uint bits=scramble(key^(uint(k+8*c+1)*0x9e3779b9u));
                d+=(draw(mu,bits)-mu)*buf[p.curve-8+k];
            }
            if(p.radius==0) buf[3*N+j+c]+=d;
            else buf[N+j+c]=d;
        }
        return;
    }
    // Develop with the local inverse characteristic-curve slope. Chroma blends
    // each layer's own residual with a common luminance residual.
    float rgb[3];
    float light=luma(j);
    if(p.amount>0.f){
        // Shadow/midtone/highlight response: Bernstein weights sum to one, so unit gains are exact.
        float t=encode(light),tone=1.f+buf[p.curve-11]*(1.f-t)*(1.f-t)
            +buf[p.curve-10]*2.f*t*(1.f-t)+buf[p.curve-9]*t*t;
        int a=3*N+j;
        float dr=buf[a],dg=buf[a+1],db=buf[a+2];
        float commonD=p.layers==1?dr:(dr+.9f*dg+.7f*db)/1.516575f;
        for(int c=0;c<3;++c){
            float v=buf[j+c],d=p.layers==1?commonD:(c==0?dr:(c==1?dg:db));
            float ref=p.layers==1?light:v;
            float stops=d*buf[curveIndex(ref)+8]*p.polarity;
            if(p.polarity>0.f && ref>.18f) stops*=1.f/(1.f+2.2f*(ref-.18f));
            if(p.layers==3){
                float neutral=commonD*buf[curveIndex(light)+8]*p.polarity;
                if(p.polarity>0.f && light>.18f) neutral/=1.f+2.2f*(light-.18f);
                stops=mix(neutral,stops,p.chroma);
            }
            rgb[c]=encode(v*exp2(clamp(stops*p.amount*tone,-3.f,3.f)));
        }
    } else {
        for(int c=0;c<3;++c)rgb[c]=encode(buf[j+c]);
    }
    grade(j,rgb[0],rgb[1],rgb[2]);
}

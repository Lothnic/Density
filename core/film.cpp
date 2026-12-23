// Ported from 1.0 native/film.cpp. Kernel, Plan and tiling are unchanged; the ctypes entry
// points are replaced by FilmStage, which builds Options from a Settings snapshot.
#include "film.h"
#include "gpu.h"
#include "lut.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <stdexcept>
#ifdef _OPENMP
#include <omp.h>
#endif
namespace {
using namespace std;
struct Kernel {
    float* buf;
    Params p;
    static float mix(float a,float b,float t){return a+(b-a)*t;}
#include "pixel.inc"
    // Passes 1 and 2 of pixel() for one row: the same sums in the same order, in blocks that suit SIMD and the cache.
    void blur(int y){
        const int W=3*p.w,N=W*p.h,r=p.radius,step=p.layers==3?1:3;
        const float *in=buf+p.source*N+y*W,*weight=buf+p.weights;
        float* out=buf+p.target*N+y*W;
        thread_local vector<float> line;  // pass 1: the row with its end pixels repeated
        if(p.op==1){
            line.resize(size_t(W)+6*size_t(r));
            for(int k=0;k<3*r;++k){line[k]=in[k%3];line[3*r+W+k]=in[W-3+k%3];}
            copy_n(in,W,line.begin()+3*r);
            in=line.data()+3*r;
        }
        float v[96];
        for(int at=0;at<W;at+=96){
            const int n=min(96,W-at);
            for(int i=0;i<n;i+=step)v[i]=in[at+i]*weight[0];
            for(int t=1;t<=r;++t){
                const float *a=in+at-(p.op==1?3*t:min(t,y)*W),*b=in+at+(p.op==1?3*t:min(t,p.h-1-y)*W),g=weight[t];
                if(step==1)for(int i=0;i<n;++i)v[i]+=g*(a[i]+b[i]);
                else for(int i=0;i<n;i+=3)v[i]+=g*(a[i]+b[i]);
            }
            if(p.op==1)for(int i=0;i<n;i+=step)out[at+i]=v[i];
            else for(int i=0;i<n;i+=step)out[at+i]+=v[i]*p.gain;
        }
    }
};
struct Plan {
    vector<float> tables;
    vector<Params> passes;
    int border=0;
    void push(Params p,int op){p.op=op;passes.push_back(p);}
    int gaussian(Params& p,double sigma){
        p.weights=int(tables.size());
        // Follow sigma so wide halation tails are not cut off at export size.
        p.radius=sigma<.30?0:min(512,int(ceil(3*sigma)));
        double sum=1;
        tables.push_back(1);
        for(int k=1;k<=p.radius;k++){
            double w=exp(-.5*k*k/(sigma*sigma));
            tables.push_back(float(w));sum+=2*w;
        }
        for(int i=0;i<=p.radius;++i)tables[p.weights+i]/=float(sum);
        return p.radius;
    }
    void spread(Params p,int target,float gain){
        p.source=1;p.target=2;push(p,1);
        p.source=2;p.target=target;p.gain=gain;push(p,2);
    }
    void emulsion(Params& p,const Options& opt,int longSide){
        // Eight effective populations. Each has a distinct exposure threshold,
        // independent Poisson occupancy and dye area. Film gate spans the selected gate width.
        const double pitch=opt.gate*1000./longSide;
        // span is the full-frame long side (export pixels). Proxies keep its crystals per film area.
        const double proxy=opt.span>0?opt.span/longSide:1.;
        const double size=pow(2.,(opt.size-4)*.25);
        const double speed=opt.iso/200.;
        // Pixel variance kept by a normalized cloud: continuous model and the discrete kernel below.
        auto blurred=[](double s){return 1/(1+4*M_PI*s*s);};
        auto kernel=[](double s){
            if(s<.30)return 1.;
            double sum=1,sq=1;
            for(int k=1;k<=min(512,int(ceil(3*s)));k++){double w=exp(-.5*k*k/(s*s));sum+=2*w;sq+=2*w*w;}
            return pow(sq/(sum*sum),2);
        };
        double radius[8],cloud[8],counts[8],weights[8],sensitivity[8],sum=0;
        // Tonal grain response as offsets from 1, read by the develop pass at curve-11.
        for(float t:{opt.shadows,opt.midtones,opt.highlights})tables.push_back(t-1.f);
        for(int i=0;i<8;i++){
            weights[i]=pow(5.,i/7.); sum+=weights[i];
            radius[i]=(2.4*pow(1.32,i)*pow(speed,.32)*size)/pitch;
            sensitivity[i]=(4./.18)*exp2((i-3.5)*1.15);
        }
        for(int i=0;i<8;i++){
            weights[i]/=sum;
            // Finite scanner aperture (at span resolution) prevents all variance disappearing.
            double area=.045/(proxy*proxy)+radius[i]*radius[i];
            counts[i]=max(.5,weights[i]*1750./(area*pow(speed,.28)));
            // Dye diffusion widens clouds (softer, weaker). Crispness tightens them at equal RMS.
            cloud[i]=min(12.,radius[i])*(1+opt.diffusion);
            double crisp=cloud[i]/(1+opt.crisp);
            double keep=sqrt(.09/(proxy*proxy)+crisp*crisp)/sqrt(.09/(proxy*proxy)+cloud[i]*cloud[i]);
            cloud[i]=crisp;
            // Proxies match the full frame's cloud variance after downscaling. Exactly 1 at full size.
            // Full-frame point deposits stay uncorrelated, so their proxy needs no correction.
            if(crisp*proxy>=.30)keep*=sqrt(crisp<.30?blurred(crisp):
                blurred(crisp)/blurred(crisp*proxy)*kernel(crisp*proxy)/kernel(crisp));
            tables.push_back(float(weights[i]/counts[i]*keep));
        }
        p.curve=int(tables.size());
        for(int j=0;j<4096;j++){
            double x=pow(j/4095.,2),slope=0;
            for(int i=0;i<8;i++){
                double u=x*sensitivity[i],e=exp(-u);
                // Developable after four or more absorbed photons (Poisson hit model).
                double capture=1-e*(1+u+.5*u*u+u*u*u/6);
                double rate=counts[i]*(opt.reversal?1-capture:capture);
                tables.push_back(float(max(0.,rate)));
                slope+=weights[i]*log(2.)*e*pow(u,4)/6;
            }
            tables.push_back(float(1/max(.065,slope)));
        }
        p.normal=int(tables.size());
        // Standard normal quantiles, solved by bisection on the normal CDF. The same for every plan.
        static const vector<float> quantiles=[]{
            vector<float> q;
            for(int i=0;i<4096;++i){
                double u=(i+.5)/4096.,lo=-9,hi=9;
                for(int it=0;it<60;++it){
                    double mid=.5*(lo+hi);
                    (.5*erfc(-mid/sqrt(2.))<u?lo:hi)=mid;
                }
                q.push_back(float(.5*(lo+hi)));
            }
            return q;
        }();
        tables.insert(tables.end(),quantiles.begin(),quantiles.end());
        int maxR=0;
        for(int i=0;i<8;){
            p.lo=i;
            // Combine unresolved point deposits. Resolved clouds keep their own footprint.
            if(cloud[i]<.30){
                while(i<8 && cloud[i]<.30)++i;
                p.radius=0;
            } else {gaussian(p,cloud[i]);++i;}
            p.hi=i;push(p,4);
            if(p.radius)spread(p,3,1);
            maxR=max(maxR,p.radius);
        }
        border+=maxR;
    }
    Plan(const Options& o,int longSide,const float* lut,int edge){
        Params p{};
        p.seed=o.seed;p.frame=o.frame;p.edge=edge;p.mixStock=o.intensity;
        if(edge)tables.assign(lut,lut+3*edge*edge*edge);
        if(!o.halo && !o.amount){push(p,8);return;}
        p.layers=3;p.threshold=o.threshold;p.clip=o.clip;push(p,0);
        if(o.halo){
            // radius is micrometres on film. Gate width sets the pixel pitch.
            double rad=max(.5,double(o.radius)/1000.*longSide/o.gate);
            for(auto [scale,gain]:{pair{.5,.25},pair{1.,.45},pair{2.2,.3}}){
                border=max(border,gaussian(p,scale*rad));
                spread(p,4,float(gain));
            }
            // Secondary multiple-reflection halo, six times wider. Backing scales all halation.
            if(o.broad>0){border=max(border,gaussian(p,6*rad));spread(p,4,o.broad);}
            p.red=o.halo*o.red*o.keep;p.green=o.halo*o.green*o.keep;p.blue=o.halo*o.blue*o.keep;
            push(p,3);
        }
        p.layers=o.layers;p.amount=o.amount*o.coefficient;p.chroma=o.chroma;
        p.polarity=o.reversal?-1.f:1.f;
        if(p.amount)emulsion(p,o,longSide);
        push(p,7);
    }
};
void cpu(float* buf,const vector<Params>& passes,int n){
    #ifdef _OPENMP
    int threads=min(omp_get_max_threads(),min(12,1+n/32000));
    #pragma omp parallel num_threads(threads)
    #endif
    {
        for(const auto& pass:passes){
            Kernel k{buf,pass};
            if(pass.op==1 || pass.op==2){
                #pragma omp for schedule(static)
                for(int y=0;y<pass.h;y++) k.blur(y);
                continue;
            }
            #ifdef _OPENMP
            #pragma omp for schedule(static)
            #endif
            for(int i=0;i<n;i++) k.pixel(i);
        }
    }
}
void validate(const Options& o,int w,int h,int edge,const float* lut){
    if(w<=0 || h<=0 || edge<0 || edge>65 || edge==1 || (edge && !lut))
        throw invalid_argument("Invalid frame or LUT");
    for(float v:{o.intensity,o.amount,o.chroma,o.iso,o.size,o.coefficient,o.radius,o.halo,o.red,o.green,o.blue,o.gate,
                 o.threshold,o.clip,o.keep,o.broad,o.shadows,o.midtones,o.highlights,o.crisp,o.diffusion,o.span})
        if(!isfinite(v) || v<0 || v>65536)throw invalid_argument("Invalid numeric parameter");
    if(o.gate<1 || o.gate>300 || max({o.shadows,o.midtones,o.highlights,o.crisp,o.diffusion})>4 || o.size>10 || o.iso<1 || o.radius>1000 || o.chroma>1 || o.intensity>1 ||
       o.halo>1 || o.threshold>.95f || o.clip>3 || o.keep>1 || o.broad>1 || o.amount>4 || o.coefficient>10 || w>1000000 || h>1000000)
        throw invalid_argument("Render parameter outside range");
    if((o.layers!=1 && o.layers!=3) || o.tile<16 || o.tile>1024 || o.iso<=0 ||
       (o.intensity && !edge) || (o.backend!=1 && o.backend!=2))
        throw invalid_argument("Invalid render settings");
}
// Tiles of `tile` px with the plan's border: f(x,y,tw,th,x0,y0,W,H), the window (x0,y0,W,H) around (x,y,tw,th).
template<class F> void tiles(int w,int h,int tile,int border,F f){
    for(int y=0;y<h;y+=tile)for(int x=0;x<w;x+=tile){
        int tw=min(w-x,tile),th=min(h-y,tile);
        int x0=max(0,x-border),y0=max(0,y-border);
        f(x,y,tw,th,x0,y0,min(w,x+tw+border)-x0,min(h,y+th+border)-y0);
    }
}
// The plan's passes for one window, with table offsets moved past `off` floats of planes.
vector<Params> place(const Plan& plan,int W,int H,int x0,int y0,int off){
    auto passes=plan.passes;
    for(auto& p:passes){
        p.w=W;p.h=H;p.x0=x0;p.y0=y0;
        p.lut=off;p.weights+=off;p.curve+=off;p.normal+=off;
    }
    return passes;
}
int planes(const Plan& plan){return plan.passes.size()==1?1:5;}
// 1.0 lumen_render. longSide is the full image's long side; (ox,oy) the region offset in it.
void render(const float* src,float* dst,int w,int h,const float* lut,int edge,const Options& o,int longSide,int ox,int oy){
    validate(o,w,h,edge,lut);
    Plan plan(o,longSide,lut,edge);
    struct Tile {int x,y,tw,th,x0,y0,W,H;};
    vector<Tile> list;
    int most=1;
    tiles(w,h,o.tile,plan.border,[&](int x,int y,int tw,int th,int x0,int y0,int W,int H){
        list.push_back({x,y,tw,th,x0,y0,W,H});most=max(most,W*H);
    });
    // With a tile or more for every thread, each renders whole tiles alone: sharing one tile's pixels means a
    // wait after every pass, which on a phone's mixed cores costs more than the work. At most 512 MB of scratch.
    int threads=1;
    #ifdef _OPENMP
    threads=int(min<size_t>(omp_get_max_threads(),(size_t(128)<<20)/(size_t(most)*3*planes(plan)+plan.tables.size())));
    #endif
    const bool alone=threads>1 && list.size()>=size_t(threads);
    exception_ptr failed;  // out of memory must not leave the parallel region
    #pragma omp parallel num_threads(threads) if(alone)
    {
        thread_local vector<float> buf;  // kept between renders: no page faults per frame
        #pragma omp for schedule(dynamic,1)
        for(int i=0;i<int(list.size());++i)try{
            const Tile t=list[size_t(i)];
            const int x=t.x,y=t.y,tw=t.tw,th=t.th,x0=t.x0,y0=t.y0,W=t.W,H=t.H;
            int off=W*H*3*planes(plan);
            buf.resize(off+plan.tables.size());
            copy(plan.tables.begin(),plan.tables.end(),buf.begin()+off);
            float* b=buf.data();
            for(int j=0;j<H;++j)
                copy_n(src+3*(size_t(y0+j)*w+x0),W*3,b+3*j*W);
            cpu(b,place(plan,W,H,ox+x0,oy+y0,off),W*H);  // one thread when nested in this region
            for(int j=0;j<th;++j)
                copy_n(b+3*((y-y0+j)*W+x-x0),3*tw,dst+3*(size_t(y+j)*w+x));
        }catch(...){
            #pragma omp critical
            failed=current_exception();
        }
        // ponytail: a buffer past 64 MB (export-size halation borders) is released, not kept per thread.
        if(buf.size()>(size_t(16)<<20))vector<float>().swap(buf);
    }
    if(failed)rethrow_exception(failed);
}
bool contains(string s,const char* word){
    transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return char(tolower(c));});
    return s.find(word)!=string::npos;
}
}  // namespace

std::string vulkanDevice(){
#ifdef WITH_VULKAN
    return deviceName(false);
#else
    throw std::runtime_error("Vulkan disabled in this build");
#endif
}

namespace {
// Options for this grade (filmcore.process); false when the film stage leaves the frame unchanged.
bool options(const Settings& s,const FrameInfo& f,int tile,Options& o,Lut& lut){
    // engine.render: Renderer 1 (physical sim) and 2 (tube) bypass the native core.
    const string cube=s.text("profile.cube");
    const bool stock=!cube.empty() && s.number("Mix");
    if(s.number("Renderer") || !(stock || s.number("Halation") || (s.number("Physical") && s.number("Grain"))))
        return false;
    const int gauge=s.integer("Gauge");
    if(gauge<0 || gauge>=int(size(gates)))throw invalid_argument("Invalid Gauge");
    // Field by field as filmcore.process; doubles narrow to float exactly where ctypes did.
    o={};
    o.seed=f.seed+uint(s.integer("Seed"));o.frame=uint(f.frame);o.tile=tile;
    o.layers=s.flag("profile.is_bw")?1:3;
    const string category=s.text("profile.category");
    o.reversal=contains(category,"positive") || contains(category,"reversal");
    lut=stock?stockTable(cube):Lut{};
    o.intensity=stock?float(s.number("Mix")/100):0.f;
    o.amount=s.number("Physical")?float(s.number("Grain")/32):0.f;
    o.chroma=float(s.number("Chroma")/100);
    const double iso=50*s.number("Grain ISO");
    o.iso=float(iso?iso:s.number("profile.iso",200));
    o.size=float(s.number("Size"));
    o.coefficient=float(s.number("profile.grain_coeff",1));
    o.radius=float(s.number("profile.halation_radius",80));
    o.halo=float(s.number("Halation")/100);
    o.red=float(s.number("profile.halation_red",1));
    o.green=float(s.number("profile.halation_green",.35));
    o.blue=float(s.number("profile.halation_blue",.12));
    o.gate=float(gates[gauge]);
    // halation.options
    const double keep=1-s.number("AH backing")/100;
    o.threshold=float(s.number("Halation threshold")/100);
    o.clip=float(s.number("Clip boost")/100*3);
    o.keep=float(keep);
    o.broad=float(s.number("Broad halo")/100*.5*keep);
    // grainctl.native
    o.shadows=float(s.number("Grain shadows")/100);
    o.midtones=float(s.number("Grain midtones")/100);
    o.highlights=float(s.number("Grain highlights")/100);
    o.crisp=float(s.number("Crispness")/100);
    o.diffusion=float(s.number("Dye diffusion")/100);
    o.span=float(f.span);
    return true;
}
int longSide(const FrameInfo& f,int w,int h){return max(f.fullWidth?f.fullWidth:w,f.fullHeight?f.fullHeight:h);}
}  // namespace

Image FilmStage::apply(Image in,const Settings& s,const FrameInfo& f) const {
    Options o;
    Lut lut;
    if(!options(s,f,tile,o,lut))return in;
    // Vulkan, or the CPU when there is no device or the frame fails (Graph::run falls back the same way).
    if(backend==Backend::Vulkan)try{
        GpuFrame g(in);
        gpu(g,s,f);
        g.finish();
        return in;
    }catch(const exception&){
    }
    o.backend=1;
    Image out(in.width,in.height);
    render(in.data.data(),out.data.data(),in.width,in.height,lut.rgb.data(),lut.edge,o,longSide(f,in.width,in.height),f.x,f.y);
    out.luma=std::move(in.luma);
    return out;
}

bool FilmStage::gpu(GpuFrame& g,const Settings& s,const FrameInfo& f) const {
#ifdef WITH_VULKAN
    if(backend!=Backend::Vulkan)return false;
    Options o;
    Lut lut;
    if(!options(s,f,tile,o,lut))return true;
    o.backend=2;
    const int w=g.width(),h=g.height();
    validate(o,w,h,lut.edge,lut.rgb.data());
    Plan plan(o,longSide(f,w,h),lut.rgb.data(),lut.edge);
    // The largest tile that fits: borders overlap, so few large tiles are the least work. The scratch (60
    // bytes a pixel) stays within the device's storage range and an eighth of its memory, and one dispatch
    // within 65535 workgroups. Same output for every size: borders cover every kernel.
    const auto fits=[&](int t){
        const size_t px=size_t(min(w,t+2*plan.border))*min(h,t+2*plan.border);
        const size_t bytes=4*(px*3*planes(plan)+plan.tables.size());
        return px<=size_t(65535)*128 && bytes<=min(g.range(),max(g.memory()/8,size_t(256)<<20));
    };
    int t=max(w,h);
    for(int next:{2560,2048,1536,1024,o.tile})if(!fits(t))t=min(t,next);
    vector<GpuFrame::Tile> list;
    int most=0;
    tiles(w,h,t,plan.border,[&](int x,int y,int tw,int th,int x0,int y0,int W,int H){
        most=max(most,W*H*3);
        list.push_back({{},x0,y0,W,H,x,y,tw,th});
    });
    const int off=most*planes(plan);
    for(auto& k:list)k.passes=place(plan,k.W,k.H,f.x+k.x0,f.y+k.y0,off);
    g.film(std::move(plan.tables),off,std::move(list));
    return true;
#else
    (void)g;(void)s;(void)f;
    return false;
#endif
}

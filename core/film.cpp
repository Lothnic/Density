// Ported from 1.0 native/film.cpp. Kernel, Plan and tiling are unchanged; the ctypes entry
// points are replaced by FilmStage, which builds Options from a Settings snapshot.
#include "film.h"
#include "gpu.h"
#include "lut.h"
#include "fastpow.h"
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
};
// Passes 1 and 2 of pixel() for one row of `n` floats: the same sums in the same order. at(t): the row t taps
// away (t<0 the other way). Four taps a round keep the sums in registers. done(i,v): float i of the row.
template<class At,class Done> void blur(const float* weight,int r,int n,int step,At at,Done done){
    float v[96];
    const float* in=at(0);
    for(int from=0;from<n;from+=96){
        const int m=min(96,n-from);
        for(int i=0;i<m;i+=step)v[i]=in[from+i]*weight[0];
        int t=1;
        for(;t+3<=r;t+=4){
            const float *a=at(-t)+from,*b=at(t)+from,*c=at(-t-1)+from,*d=at(t+1)+from,
                        *e=at(-t-2)+from,*f=at(t+2)+from,*g=at(-t-3)+from,*h=at(t+3)+from,*w=weight+t;
            const auto four=[&](int i){v[i]=v[i]+w[0]*(a[i]+b[i])+w[1]*(c[i]+d[i])+w[2]*(e[i]+f[i])+w[3]*(g[i]+h[i]);};
            if(step==1)for(int i=0;i<m;++i)four(i);
            else for(int i=0;i<m;i+=3)four(i);
        }
        for(;t<=r;++t){
            const float *a=at(-t)+from,*b=at(t)+from,g=weight[t];
            if(step==1)for(int i=0;i<m;++i)v[i]+=g*(a[i]+b[i]);
            else for(int i=0;i<m;i+=3)v[i]+=g*(a[i]+b[i]);
        }
        if(step==1)for(int i=0;i<m;++i)done(from+i,v[i]);
        else for(int i=0;i<m;i+=3)done(from+i,v[i]);
    }
}
struct Plan {
    vector<float> tables;
    vector<Params> passes;
    vector<double> glows;  // sigma of each halation blur, in pixels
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
                border=max(border,gaussian(p,scale*rad));glows.push_back(scale*rad);
                spread(p,4,float(gain));
            }
            // Secondary multiple-reflection halo, six times wider. Backing scales all halation.
            if(o.broad>0){border=max(border,gaussian(p,6*rad));glows.push_back(6*rad);spread(p,4,o.broad);}
            p.red=o.halo*o.red*o.keep;p.green=o.halo*o.green*o.keep;p.blue=o.halo*o.blue*o.keep;
            push(p,3);
        }
        p.layers=o.layers;p.amount=o.amount*o.coefficient;p.chroma=o.chroma;
        p.polarity=o.reversal?-1.f:1.f;
        if(p.amount)emulsion(p,o,longSide);
        push(p,7);
    }
};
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
// A blur of the plan: its row and column passes and, for a dye cloud, the pass that deposits the crystals.
struct Spread {Params deposit,rows,columns;};
// The phone build may differ from the desktop by one 8-bit level, as the GPU may (tests/test_develop.cpp).
#ifdef LUMEN_LITE
constexpr bool lite=true;
#else
constexpr bool lite=false;
#endif
typedef float Vec4 __attribute__((vector_size(16)));
inline Vec4 load(const float* p){Vec4 v;memcpy(&v,p,16);return v;}
// A wide glow on a grid `cell` times coarser: box average, a narrower blur, cubic B-spline back up. Their
// variances add up to sigma^2, and at two cells or more per sigma nothing of the grid is left to see.
struct Coarse {
    int cell=1,radius=0;
    vector<float> weights,spline;  // spline: four per pixel of a cell
    Coarse(double sigma){
        cell=lite?min(64,int(sigma/2)):1;
        if(cell<2){cell=1;return;}
        const double s=sqrt(sigma*sigma-(cell*cell-1)/12.-cell*cell/3.)/cell;
        radius=int(ceil(3*s));
        double sum=0;
        for(int k=0;k<=radius;++k){weights.push_back(float(exp(-.5*k*k/(s*s))));sum+=(k?2:1)*double(weights[k]);}
        for(float& w:weights)w/=float(sum);
        for(int i=0;i<cell;++i){
            double t=(i+.5)/cell+.5;t-=floor(t);
            for(double v:{(1-t)*(1-t)*(1-t),3*t*t*t-6*t*t+4,-3*t*t*t+3*t*t+3*t+1,t*t*t})spline.push_back(float(v/6));
        }
    }
    int reach()const{return (radius+3)*cell;}
    // The second of the four grid points around pixel i, i>=0.
    int at(int i)const{return (2*i+1+cell)/(2*cell)-1;}
};
// The latest rows of a plane, by y.
struct Ring {
    vector<float> data;
    int count=0,width=0;
    void size(int rows,int floats){count=rows;width=floats;if(data.size()<size_t(rows)*floats)data.resize(size_t(rows)*floats);}
    float* row(int y){return data.data()+size_t(y%count)*width;}
};
// 1.0 lumen_render. longSide is the full image's long side; (ox,oy) the region offset in it.
// The frame is cut into blocks. In a block every pass runs row by row, as soon as the rows it reads are there, so
// only the rows within reach of the blurs are held (about 1 MB: they stay in the cache) and borders are
// computed only by the passes that need them. Same output for every block size.
void render(const float* src,float* dst,int w,int h,const float* lut,int edge,const Options& o,int longSide,int ox,int oy){
    validate(o,w,h,edge,lut);
    const Plan plan(o,longSide,lut,edge);
    const Params *flare=nullptr,*plain=nullptr;
    vector<Spread> glows,clouds;
    int reachGlow=0,reachCloud=0;
    {
        Params deposit{},rows{};
        for(const auto& p:plan.passes){
            if(p.op==1)rows=p;
            if(p.op==2){
                (p.target==4?glows:clouds).push_back({deposit,rows,p});
                int& reach=p.target==4?reachGlow:reachCloud;
                reach=max(reach,p.radius);
            }
            if(p.op==3)flare=&p;
            if(p.op==4){deposit=p;if(!p.radius)plain=&p;}
        }
    }
    vector<Coarse> coarse;
    reachGlow=0;
    for(size_t k=0;k<glows.size();++k){
        coarse.emplace_back(plan.glows[k]);
        reachGlow=max(reachGlow,coarse[k].cell>1?coarse[k].reach():glows[k].rows.radius);
    }
    const bool gradeOnly=plan.passes.size()==1,emulsion=plain || !clouds.empty();
    const int blockW=min(o.tile,256),blockH=o.tile,both=reachGlow+reachCloud,W=min(w,blockW+2*both),F=3*W,off=5*F;
    const int across=(w+blockW-1)/blockW,down=(h+blockH-1)/blockH;
    size_t held=size_t(off)+plan.tables.size()+size_t(2)*(both+2)*F;
    for(const auto& k:glows)held+=size_t(reachGlow+k.rows.radius+1)*F;
    for(const auto& k:clouds)held+=size_t(reachCloud+k.rows.radius+1)*F;
    int threads=1;
    #ifdef _OPENMP
    threads=int(min<size_t>(min(omp_get_max_threads(),across*down),max<size_t>(1,(size_t(128)<<20)/held)));  // at most 512 MB
    #endif
    vector<float> table;  // the stock's, four floats a colour: one SIMD load each
    if(lite && edge)for(int i=0;i<edge*edge*edge;++i)table.insert(table.end(),{lut[3*i],lut[3*i+1],lut[3*i+2],0});
    exception_ptr failed;  // out of memory must not leave the parallel region
    #pragma omp parallel num_threads(threads) if(threads>1)
    {
        // Kept between renders: no page faults per frame.
        thread_local vector<float> buf,line;
        thread_local Ring image,source,graded,density;
        thread_local vector<Ring> glowRows,cloudRows,smooth;  // of a coarse glow: rows blurred along x, then along y too
        vector<vector<float>> box(glows.size());
        vector<int> made(glows.size());
        bool ready=false;
        #pragma omp for schedule(dynamic,1)
        for(int block=0;block<across*down;++block)try{
            // buf: one row of each of the five planes, then the tables.
            if(!ready){
                buf.resize(off+plan.tables.size());
                copy(plan.tables.begin(),plan.tables.end(),buf.begin()+off);
                image.size(reachGlow+1,F);source.size(reachGlow+1,F);graded.size(reachCloud+1,F);density.size(reachCloud+1,F);
                if(glowRows.size()<glows.size())glowRows.resize(glows.size());
                if(cloudRows.size()<clouds.size())cloudRows.resize(clouds.size());
                if(smooth.size()<glows.size())smooth.resize(glows.size());
                for(size_t k=0;k<glows.size();++k){
                    const Coarse& c=coarse[k];
                    if(c.cell==1){glowRows[k].size(reachGlow+glows[k].rows.radius+1,F);continue;}
                    const int cells=4*(W/c.cell+2);
                    glowRows[k].size(reachGlow/c.cell+c.radius+6,cells);smooth[k].size(4,cells);
                }
                for(size_t k=0;k<clouds.size();++k)cloudRows[k].size(reachCloud+clouds[k].rows.radius+1,F);
                ready=true;
            }
            float* const b=buf.data();
            const int xa=block%across*blockW,xb=min(w,xa+blockW),ya=block/across*blockH,yb=min(h,ya+blockH);
            const int gx=max(0,xa-reachCloud),gX=min(w,xb+reachCloud),gy=max(0,ya-reachCloud),gY=min(h,yb+reachCloud);  // graded light
            const int sx=max(0,gx-reachGlow),sX=min(w,gX+reachGlow),sy=max(0,gy-reachGlow),sY=min(h,gY+reachGlow);     // its source
            const auto pixels=[&](Params p,int y,int from,int to){
                if(lite && p.op==0 && p.threshold<=0 && p.clip<=0){
                    float* q=b;
                    for(int i=3*(from-sx);i<3*(to-sx);++i){const float v=fast::linear(q[i]),v2=v*v;q[i]=v;q[F+i]=v2*v2;}
                    fill_n(b+3*F,2*F,0.f);
                    return;
                }
                if(lite && p.op==7 && p.amount<=0){
                    for(int i=3*(from-sx);i<3*(to-sx);++i)b[i]=fast::display(b[i]);
                    p.op=8;
                }
                if(lite && p.op==3){
                    const float absorb[3]={p.red,p.green,p.blue};
                    const float* flare=b+4*F;
                    for(int i=3*(from-sx);i<3*(to-sx);i+=3)for(int c=0;c<3;++c)
                        b[i+c]=fast::clip(b[i+c]+absorb[c]*max(0.f,flare[i+c]-b[F+i+c]));
                    return;
                }
                if(lite && p.op==8 && p.mixStock>0){  // Kernel::grade, a colour at a time
                    const int n=edge;
                    const float scale=float(n-1);
                    const auto mix=[](Vec4 a,Vec4 b,float t){return a+(b-a)*t;};
                    for(int i=3*(from-sx);i<3*(to-sx);i+=3){
                        const Vec4 in{fast::clip(b[i]),fast::clip(b[i+1]),fast::clip(b[i+2]),0};
                        float x=in[0]*scale,y=in[1]*scale,z=in[2]*scale;
                        const int ix=min(int(x),n-2),iy=min(int(y),n-2),iz=min(int(z),n-2);
                        x-=float(ix);y-=float(iy);z-=float(iz);
                        const float *k=&table[4*size_t(ix+n*(iy+n*iz))],*kz=k+4*n*n;
                        const int dy=4*n;
                        const Vec4 near=mix(mix(load(k),load(k+4),x),mix(load(k+dy),load(k+dy+4),x),y),
                                   far=mix(mix(load(kz),load(kz+4),x),mix(load(kz+dy),load(kz+dy+4),x),y),
                                   v=mix(in,mix(near,far,z),p.mixStock);
                        b[i]=v[0];b[i+1]=v[1];b[i+2]=v[2];
                    }
                    return;
                }
                p.w=W;p.h=1;p.x0=ox+sx;p.y0=oy+y;
                p.lut=off;p.weights+=off;p.curve+=off;p.normal+=off;
                Kernel k{b,p};
                for(int i=from-sx;i<to-sx;++i)k.pixel(i);
            };
            // Plane 1's row blurred along x into `out`, for x in [from,to).
            const auto along=[&](const Params& p,float* out,int from,int to){
                const int r=p.radius,n=3*(to-from);
                const float* in=b+F-3*sx;
                if(from-r<0 || to+r>w){  // the frame's end pixels repeat
                    line.resize(size_t(n)+6*size_t(r));
                    for(int x=from-r;x<to+r;++x)copy_n(in+3*min(max(x,0),w-1),3,line.data()+3*(x-from+r));
                    in=line.data()+3*(r-from);
                }
                in+=3*from;out+=3*(from-sx);
                blur(b+off+p.weights,r,n,p.layers==3?1:3,[&](int t){return in+3*t;},[&](int i,float v){out[i]=v;});
            };
            // Coarse glows. Grid rows and columns count from the frame's corner; a ring row starts at column sx/cell.
            const auto gather=[&](size_t k,int y){  // plane 1's row into the box averages; a full box is blurred along x
                const Coarse& c=coarse[k];
                auto& sum=box[k];
                if(y%c.cell==0 || y==sy)sum.assign(F,0.f);
                for(int i=0;i<3*(sX-sx);++i)sum[i]+=b[F+i];
                if(y%c.cell!=c.cell-1 && y!=h-1)return;
                const int first=sx/c.cell,n=(sX-1)/c.cell+1-first,r=c.radius;
                line.assign(4*size_t(n+2*r),0.f);
                float* cells=line.data()+4*r;
                for(int i=0;i<n;++i){
                    const int from=max(sx,(first+i)*c.cell),to=min(sX,(first+i+1)*c.cell);
                    Vec4 v{};
                    for(int x=from;x<to;++x){const float* q=&sum[3*(x-sx)];v+=Vec4{q[0],q[1],q[2],0};}
                    v*=1.f/float((to-from)*(y%c.cell+1));
                    memcpy(cells+4*i,&v,16);
                }
                for(int i=1;i<=r;++i){copy_n(cells,4,cells-4*i);copy_n(cells+4*(n-1),4,cells+4*(n-1+i));}
                float* out=glowRows[k].row(y/c.cell);
                blur(c.weights.data(),r,4*n,1,[&](int t){return cells+4*t;},[&](int i,float v){out[i]=v;});
            };
            const auto lift=[&](size_t k,int y,float gain){  // the glow's row y, added to plane 4
                const Coarse& c=coarse[k];
                const int first=sx/c.cell,n=(sX-1)/c.cell+1-first,last=(h-1)/c.cell,j=c.at(y);
                for(int& m=made[k];m<=min(j+2,last);++m){
                    float* out=smooth[k].row(m);
                    blur(c.weights.data(),c.radius,4*n,1,[&](int t){return glowRows[k].row(min(max(m+t,0),last));},[&](int i,float v){out[i]=v;});
                }
                line.resize(4*size_t(n));
                const float *w4=&c.spline[4*(y%c.cell)],*q[4];
                for(int t=0;t<4;++t)q[t]=smooth[k].row(min(max(j-1+t,0),last));
                for(int i=0;i<4*n;++i)line[i]=gain*(w4[0]*q[0][i]+w4[1]*q[1][i]+w4[2]*q[2][i]+w4[3]*q[3][i]);
                float* out=b+4*F-3*sx;
                for(int x=gx;x<gX;++x){
                    const int i=c.at(x)-1-first;
                    const float* wx=&c.spline[4*(x%c.cell)];
                    Vec4 v;
                    if(i>=0 && i+3<n)v=wx[0]*load(&line[4*i])+wx[1]*load(&line[4*i+4])+wx[2]*load(&line[4*i+8])+wx[3]*load(&line[4*i+12]);
                    else{v=Vec4{};for(int t=0;t<4;++t)v+=wx[t]*load(&line[4*min(max(i+t,0),n-1)]);}
                    out[3*x]+=v[0];out[3*x+1]+=v[1];out[3*x+2]+=v[2];
                }
            };
            // The blurred rows summed along y, added to `plane`'s row.
            const auto down=[&](const Params& p,Ring& rows,int y,int plane,int from,int to){
                float* out=b+plane*F+3*(from-sx);
                const float gain=p.gain;
                blur(b+off+p.weights,p.radius,3*(to-from),p.layers==3?1:3,
                     [&](int t){return rows.row(min(max(y+t,0),h-1))+3*(from-sx);},[&](int i,float v){out[i]+=v*gain;});
            };
            const auto develop=[&](int y){
                if(emulsion){
                    copy_n(graded.row(y),F,b);copy_n(density.row(y),F,b+3*F);
                    for(size_t k=0;k<clouds.size();++k)down(clouds[k].columns,cloudRows[k],y,3,xa,xb);
                }
                pixels(plan.passes.back(),y,xa,xb);
                copy_n(b+3*(xa-sx),3*(xb-xa),dst+3*(size_t(y)*w+xa));
            };
            int nextLight=gy,nextOut=ya;
            for(size_t k=0;k<glows.size();++k)if(coarse[k].cell>1)made[k]=max(0,coarse[k].at(gy)-1);
            const auto light=[&](int y){
                if(flare){
                    copy_n(image.row(y),F,b);copy_n(source.row(y),F,b+F);
                    fill_n(b+4*F,F,0.f);
                    for(size_t k=0;k<glows.size();++k)
                        if(coarse[k].cell>1)lift(k,y,glows[k].columns.gain);
                        else down(glows[k].columns,glowRows[k],y,4,gx,gX);
                    pixels(*flare,y,gx,gX);
                }
                if(!emulsion){develop(y);return;}
                copy_n(b,F,graded.row(y));
                fill_n(b+3*F,F,0.f);
                if(plain)pixels(*plain,y,gx,gX);
                copy_n(b+3*F,F,density.row(y));
                for(size_t k=0;k<clouds.size();++k){
                    pixels(clouds[k].deposit,y,gx,gX);
                    along(clouds[k].rows,cloudRows[k].row(y),xa,xb);
                }
                for(;nextOut<yb && (nextOut+reachCloud<=y || y==gY-1);++nextOut)develop(nextOut);
            };
            for(int y=sy;y<sY;++y){
                copy_n(src+3*(size_t(y)*w+sx),3*(sX-sx),b);
                if(gradeOnly){develop(y);continue;}
                pixels(plan.passes.front(),y,sx,sX);
                if(flare){
                    copy_n(b,F,image.row(y));copy_n(b+F,F,source.row(y));
                    for(size_t k=0;k<glows.size();++k)
                        if(coarse[k].cell>1)gather(k,y);
                        else along(glows[k].rows,glowRows[k].row(y),gx,gX);
                }
                for(;nextLight<gY && (nextLight+reachGlow<=y || y==sY-1);++nextLight)light(nextLight);
            }
        }catch(...){
            #pragma omp critical
            failed=current_exception();
        }
        // ponytail: past 16 MB (the widest export halos) the rows are released, not kept per thread.
        if(held>(size_t(4)<<20))vector<Ring>().swap(glowRows),smooth.clear(),image=source=graded=density=Ring();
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

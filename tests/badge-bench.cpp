#include "badge.hpp"
using namespace dl;
// One tile per variant of each template. War trim, resampling, glare, quantization.
Image tile(const Image& ref, int i,int mode){
    Image out{92,100,vector<uint8_t>(92*100*3,40)};
    int w=mode==0?57:mode==1?50:35;
    int x0=46-w/2+(i*7%9-4),y0=50-int(w*.59)+(i*5%9-4);
    int h=int(w*1.19);
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        int u=x0+x,v=y0+y;
        for(int k=0;k<3;k++){
            int sum=0;
            for(int j=0;j<4;j++)for(int z=0;z<4;z++)
              sum+=ref.pixel((4*x+z)*ref.w/(4*w),(4*y+j)*ref.h/(4*h))[k];
            int a=sum/16;
            if(mode){
                if (x<.127*w || x>.873*w || y<.15*h || y>.94*h-.47*std::abs(x-w*.5))
                    a=(x+y)%8+187;
                a=int(a*(mode==1?.86:.72)+8*(k+1));
                a=a/10*10;
                if(mode==2&&x>.66*w&&y<.36*h)a=182;
            }
            out.pixel(u,v)[k]=a;
        }
    }
    return out;
}
int main(int argc,char** argv){
    if(argc!=3){cerr<<"badge-bench catalog.json badges/\n";return 2;}
    auto data=load(argv[1]);
    Badges b;vector<pair<int,Image>> refs;
    for(size_t n=0;n<data.size();n++){
        auto r=data.at(n);
        auto file=fs::path(argv[2])/(r["name"].text()+".png");
        if(!fs::exists(file))continue;
        int id=r["id"].number();
        auto im=still(file);
        b.add(id,im);refs.emplace_back(id,im);
    }
    if(refs.empty()){cerr<<"No templates found"<<std::endl;return 1;}
    for(int mode=0;mode<3;mode++){
        vector<double> times;
        int a=0,c=0,m=0;
        for(auto& [id,im]:refs){
            auto pic=tile(im,id,mode);
            double t=now();auto f=b.rank(pic,46,50,mode==2?42:57);
            times.push_back((now()-t)*1e3);
            if(f.empty())++m;
            else if(f.front()==id)++a;
            if(std::find(f.begin(),f.end(),id)!=f.end())++c;
        }
        std::sort(times.begin(),times.end());
        cout<<"mode "<<mode<<" n "<<refs.size()<<" top1 "<<a<<" in list "<<c<<" skipped "<<m<<" ms "<<times[times.size()/2]<<std::endl;
    }
}

#include "vision.hpp"
#include "scenarios.hpp"
using namespace scenarios;
static Image replayFrame(const Image& src,bool withClan){
    // Reuse the glyphs of the offline demo in the right-aligned replay HUD.
    Image dst{src.w,src.h,vector<uint8_t>(src.rgb.size(),27)};
    constexpr int top=128;
    for(int y=top;y<top+40;++y)for(int x=535;x<735;++x)
        dst.pixel(x,y)[0]=222;
    auto copy=[&](Box b,int dx,int dy){
        for(int y=0;y<b.h;++y)for(int x=0;x<b.w;++x){
            auto a=src.pixel(b.x+x,b.y+y);
            if(a[0]>100)std::fill_n(dst.pixel(dx+x,dy+y),3,a[0]);
        }
    };
    copy({52,71,94,28},695,top-46);
    if(withClan)copy({52,107,148,25},576,top+7);
    copy({703,91,92,34},690,top+82);
    return dst;
}
static void expectReading(Vision& vision,const Image& img,const string& name,const string& clan,bool replay){
    Tracker tracker;
    optional<Query> q;
    for(int i=0;i<6&&!q;++i){
        auto r=vision.read(img,i%3,{},i<2);
        if(!r)continue;
        check(r->replay==replay&&r->seconds==179,"layout and timer "+name);
        q=tracker.add(*r,i*.15);
    }
    check(q&&q->name==name&&q->clan==clan&&q->replay==replay,
          "OCR "+name+" / "+clan+" ("+(replay?"replay":"live")+") got "+
          (q?q->name+" / "+q->clan:vision.reason));
}
int main(){
    try{
        Options opts;opts.live=true;opts.lang="eng";opts.noExamples=true;
        Vision v(opts);
        auto img=still("tests/frame.png");
        expectReading(v,img,"Nova","North Star",false);
        expectReading(v,still("tests/spaced.png"),"panda eyes","North Star",false);
        expectReading(v,still("tests/noclan.png"),"Airon","",false);
        expectReading(v,replayFrame(img,true),"Nova","North Star",true);
        expectReading(v,replayFrame(img,false),"Nova","",true);
        // A red patch below the normal timer is not necessarily a replay.
        for(int y=160;y<200;++y)for(int x=545;x<728;++x){
            auto a=img.pixel(x,y);a[0]=222;a[1]=27;a[2]=27;
        }
        expectReading(v,img,"Nova","North Star",false);
        cout<<"Проверки OCR — "<<checks<<'\n';
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}

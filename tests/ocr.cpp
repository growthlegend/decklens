#include "panel.hpp"
#include "vision.hpp"
#include "scenarios.hpp"
using namespace scenarios;
static void goldenName(Image& img){
    // At the edge of a YUV 4:2:0 block the red-green difference of a
    // gold glyph can pass the red test while its centre fails it.
    for(int y=70;y<103;++y)for(int x=46;x<480;++x){
        auto p=img.pixel(x,y);
        int n=std::clamp(int(p[0])-22,0,233);
        p[1]=33+n*(196-33)/233;
        p[2]=53+n*(56-53)/233;
    }
}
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
static Image chineseFrame(const Image& src,bool replay){
    auto frame=replay?replayFrame(src,true):src;
    auto line=[&](int sample,Box dest){
        auto glyphs=still("tests/nicks/samples/"+to_string(sample)+".pgm");
        int width=std::lround((glyphs.w-28)*dest.h/56.);
        check(width<=dest.w,"nickname fits fixture");
        for(int i=0;i<dest.h;++i)for(int j=0;j<dest.w;++j){
            int x=replay?dest.w-1-j:j;
            auto p=frame.pixel(dest.x+x,dest.y+i);
            int k=replay?width-1-j:j;
            int opacity=j<width?255-*glyphs.pixel(14+k*(glyphs.w-28)/width,14+i*56/dest.h):0;
            bool red=!replay&&sample==7;
            p[0]=27+228*opacity/255;
            p[1]=27+(red?76:228)*opacity/255;
            p[2]=27+(red?94:228)*opacity/255;
        }
    };
    line(7,replay?Box{540,82,248,27}:Box{52,72,285,27});
    line(6,replay?Box{548,134,176,24}:Box{52,107,225,24});
    return frame;
}
static Query expectReading(Vision& vision,const Image& img,const string& name,const string& clan,bool replay){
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
    return *q;
}
static void pipeline(const Query& q){
    Options o;o.live=true;o.me="#OWN";
    for(auto [filter,type,game,label]:{
        std::tuple{"pvp","PvP","Ladder","Кубки"},
        std::tuple{"pathoflegend","pathOfLegend","Ranked1v1_NewArena","Рейтинг"},
        std::tuple{"classic","trail","Showdown_Friendly","Классика"}}){
        o.mode=filter;
        auto event=battle(type,game);
        auto player=event["team"];
        player.at(0)["cards"].at(1).put("evolutionLevel",Json::num(1));
        player.at(0)["cards"].at(3).put("evolutionLevel",Json::num(2));
        if(q.replay){
            auto opponent=event["opponent"];
            event.put("opponent",player);event.put("team",opponent);
        }
        auto request=[&](const string& path,double)->string{
            if(q.replay&&path=="/players/%23OWN/battlelog")return journal({event}).dump();
            if(!q.replay&&path=="/clans?name=North%20Star&limit=400")
                return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
            if(!q.replay&&path=="/clans/%23ST1/members")
                return R"({"items":[{"name":"Nova","tag":"#XYZ"}]})";
            if(!q.replay&&path=="/players/%23XYZ/battlelog")return journal({event}).dump();
            throw Error("Unexpected request in OCR pipeline "+path);
        };
        auto answer=lookupLive(o,q,{},now()+2,request);
        auto data=panelPayload(answer.player,answer.h,-1,PanelView::Live);
        auto cards=data["cards"];
        check(cards.size()==8&&cards.at(1)["form"].number()==1&&cards.at(3)["form"].number()==2,
              "OCR to panel preserves 8 cards, evolution and hero");
        check(data["subtitle"].text()==label&&data["rate"].text()=="1/1"&&!data["tentative"].yes(),
              "panel reports the actual sample and mode");
        auto text=data.dump();
        check(text.find("Nova")==string::npos&&text.find("#XYZ")==string::npos&&text.find("North Star")==string::npos,
              "live panel does not leak identities");
        auto tentative=panelPayload(answer.player,answer.h,12,PanelView::Tentative);
        check(tentative["source"].text()=="НЕ ПРОВЕРЕНО"&&tentative["tentative"].yes()&&
              tentative["subtitle"].text().find("12 с")!=string::npos,"visible cache and tentative warnings");
    }
}

int main(int argc,char** argv){
    try{
        auto img=still("tests/frame.png");
        if(argc==2){
            string arg=argv[1];
            if(arg=="--gold-ppm")goldenName(img);
            else if(arg=="--replay-ppm")img=replayFrame(img,true);
            else if(arg=="--cjk-ppm"||arg=="--cjk-replay-ppm")img=chineseFrame(img,arg=="--cjk-replay-ppm");
            else throw Error("Unknown fixture");
            cout<<"P6\n"<<img.w<<" "<<img.h<<"\n255\n";
            cout.write(reinterpret_cast<const char*>(img.rgb.data()),img.rgb.size());
            return cout?0:1;
        }
        Options opts;opts.live=true;opts.lang="eng";opts.noExamples=true;
        Vision v(opts);
        pipeline(expectReading(v,img,"Nova","North Star",false));
        expectReading(v,still("tests/spaced.png"),"panda eyes","North Star",false);
        expectReading(v,still("tests/noclan.png"),"Airon","",false);
        pipeline(expectReading(v,replayFrame(img,true),"Nova","North Star",true));
        expectReading(v,replayFrame(img,false),"Nova","",true);
        // A white label on a red ribbon can turn pink after downsampling.
        // It must not be reclassified as a player without a clan.
        auto faded=replayFrame(img,true);
        for(int y=132;y<163;++y)for(int x=541;x<729;++x){
            auto p=faded.pixel(x,y);
            if(p[1]>100){
                p[0]=226;
                p[1]=p[2]=int(p[1])*2/3;
            }
        }
        expectReading(v,faded,"Nova","North Star",true);
        // A red patch below the normal timer is not necessarily a replay.
        for(int y=160;y<200;++y)for(int x=545;x<728;++x){
            auto a=img.pixel(x,y);a[0]=222;a[1]=27;a[2]=27;
        }
        expectReading(v,img,"Nova","North Star",false);
        cout<<"Проверки OCR — "<<checks<<'\n';
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}

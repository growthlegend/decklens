#include "vision.hpp"
#include "nickname.hpp"
#include <string_view>
#include <numeric>
#include <sys/stat.h>
namespace dl {
namespace {
enum Ink {Light,Red,Gold,Ribbon,Pale,ClanText};
// H.264 chroma subsampling can make part of a gold glyph look red. Try the
// narrower gold mask before accepting the fragment as a complete red label.
constexpr std::array nameInks{Gold,Red,Light};
struct Strip {int y,h;int center()const{return y+h/2;}};
struct Screen {int pad,width;double sy;};
optional<Screen> screen(const Image& img){
    int w=img.w,h=img.h,pad=0;
    if(w<220||h<450)return {};
    if(double(w)/h>.49){
        int target=std::lround(h*390./844),border=(w-target)/2;
        auto dark=[&](bool right){
            int sum=0;
            for(int i=0;i<10;++i)for(int j=0;j<32;++j){
                int x=int((i+.5)*border*.085);
                auto p=img.pixel(right?w-1-x:x,(2*j+1)*h/64);
                sum+=p[0]+p[1]+p[2];
            }
            return sum<15*3*320;
        };
        if(dark(false)&&dark(true)){pad=border;w=target;}
    }
    if(double(w)/h<=.405||double(w)/h>=.62)return {};
    return Screen{pad,w,w/800.};
}
// Catmull-Rom interpolation. Precompute coefficients once for each row and column.
struct Kernel {int i[4];float a[4];};
vector<Kernel> taps(int n,int length,double start,double step){
    vector<Kernel> weights(n);
    for(int j=0;j<n;++j){
        double x=start+(j+.5)*step-.5;
        int b=std::floor(x);
        float t=x-b,t2=t*t,t3=t2*t;
        auto& k=weights[j];
        for(int p=0;p<4;++p)k.i[p]=std::clamp(b+p-1,0,length-1);
        k.a[0]=-.5f*t+t2-.5f*t3;k.a[1]=1-2.5f*t2+1.5f*t3;
        k.a[2]=.5f*t+2*t2-1.5f*t3;k.a[3]=-.5f*t2+.5f*t3;
    }
    return weights;
}
template<int channels> vector<uint8_t> resize(const vector<uint8_t>& in,int iw,int ih,
                        double x,double y,double dx,double dy,int w,int h){
    auto xs=taps(w,iw,x,dx),ys=taps(h,ih,y,dy);
    vector<uint8_t> out(w*h*channels);
    for(int j=0;j<h;++j){
        auto& b=ys[j];
        for(int i=0;i<w;++i){
            auto& a=xs[i];
            for(int c=0;c<channels;++c){
                float s=0;
                for(int l=0;l<4;++l){
                    auto row=in.data()+channels*(b.i[l]*iw)+c;
                    s+=b.a[l]*(a.a[0]*row[a.i[0]*channels]+a.a[1]*row[a.i[1]*channels]+
                               a.a[2]*row[a.i[2]*channels]+a.a[3]*row[a.i[3]*channels]);
                }
                out[(j*w+i)*channels+c]=std::clamp(int(s+.5f),0,255);
            }
        }
    }
    return out;
}
Image extract(const Image& img,Screen s,Box b,int scale=1){
    int w=b.w*scale,h=b.h*scale;
    return {w,h,resize<3>(img.rgb,img.w,img.h,s.pad+b.x*s.width/800.,b.y*s.sy,
                          s.width/(800.*scale),s.sy/scale,w,h)};
}
int intensity(const uint8_t* p,Ink ink,int shift=0){
    int r=p[0],g=p[1],b=p[2];
    // Chroma is shared by four pixels in 4:2:0. Locate thin strokes with
    // full-resolution luma, then require a colour difference to reject grey.
    int luma=(77*r+150*g+29*b)/256;
    switch(ink){
        case Light:return min({r-172-shift,g-172-shift,b-163-shift,74-max(r,g)+min(r,b)});
        case Pale:return min({r-185-shift,g-185-shift,b-155-shift});
        // White strokes can pick up the red replay ribbon's chroma.
        // Require a minimum green/blue contribution to keep the ribbon out.
        case ClanText:return min(luma,(g+b)/2+18)-143-shift;
        case Red:return min({luma-97-shift,r-g-25,r-b-15});
        case Gold:return min({luma-127-shift,g-b-20,r-b-43});
        case Ribbon:return min({r-130,45-g,r-g-116,r-b-92});
    }
    return -1;
}
vector<Strip> bands(const Image& img,Box area,Ink ink,int low,int high,int gap=2,int need=3){
    vector<Strip> out;
    int a=-1,last=-1,good=0;
    auto finish=[&]{
        if(a>=0&&last-a+1>=low&&last-a+1<=high&&(ink!=Ribbon||good>=9))out.push_back({a,last-a+1});
    };
    for(int y=area.y;y<min(area.y+area.h,img.h);++y){
        int count=0;
        for(int x=area.x;x<area.x+area.w&&count<need;++x)
            count+=intensity(img.pixel(x,y),ink)>0;
        if(count<need)continue;
        if(a<0||y-last>gap+1){finish();a=y;good=0;}
        last=y;++good;
    }
    finish();
    return out;
}
optional<Box> segment(const Image& img,Strip row,int x0,int x1,Ink ink,bool right=false,int maxGap=24){
    int a=-1,last=-1;
    optional<Box> box;
    auto finish=[&]{
        if(a>=0&&last-a>=16&&(!box||right))box=Box{a,row.y,last-a+1,row.h};
    };
    for(int x=x0;x<x1;++x){
        bool on=false;
        for(int y=row.y;y<row.y+row.h&&!on;++y)on=intensity(img.pixel(x,y),ink)>0;
        if(!on)continue;
        if(a<0||x-last>maxGap){finish();a=x;}
        last=x;
    }
    finish();
    return box;
}
// Flood-fill foreground. Remove isolated specks, preserving dots and accents.
void despeckle(vector<uint8_t>& mask,int w,int h,int minimum){
    vector<uint8_t> visited(mask.size());
    vector<int> group;
    for(int i=0;i<w*h;++i){
        if(!mask[i]||visited[i])continue;
        group.clear();group.push_back(i);visited[i]=1;
        for(size_t j=0;j<group.size();++j){
            int x=group[j]%w,y=group[j]/w;
            for(int yy=max(0,y-1);yy<=min(h-1,y+1);++yy)
                for(int xx=max(0,x-1);xx<=min(w-1,x+1);++xx){
                    int k=yy*w+xx;
                    if(mask[k]&&!visited[k]){group.push_back(k);visited[k]=1;}
                }
        }
        if(int(group.size())<minimum)for(int k:group)mask[k]=0;
    }
}
Crop prepare(const Image& source,Ink ink,int shift,int scale,bool soft){
    int w=source.w,h=source.h;
    vector<uint8_t> mask(w*h);
    vector<int> scores(w*h);
    int peak=0;
    for(int i=0;i<w*h;++i){
        int q=intensity(source.rgb.data()+3*i,ink,shift);
        peak=max(peak,q);
        scores[i]=q;
    }
    // Adaptive threshold and unsharp masking on the glyph colour, not the background.
    for(int i=0;i<w*h;++i){
        int s=scores[i];
        if(soft){
            if(i%w>0&&i%w<w-1&&i>=w&&i+w<w*h)
                s+=(4*s-scores[i-1]-scores[i+1]-scores[i-w]-scores[i+w])/8;
            s+=std::clamp((48-peak)/2,-8,14);
        }
        mask[i]=soft?std::clamp(128+8*s,0,255):(s>0?255:0);
    }
    despeckle(mask,w,h,scale*scale+1);
    int l=w,r=-1,t=h,b=-1,count=0;
    for(int i=0;i<w*h;++i)if(mask[i]>=128){
        l=min(l,i%w);r=max(r,i%w);t=min(t,i/w);b=max(b,i/w);++count;
    }
    if(count<18||b-t<2||r-l<2)return {};
    int gap=0,run=0;
    for(int x=l;x<=r;++x){
        bool occupied=false;
        for(int y=t;y<=b&&!occupied;++y)occupied=mask[y*w+x]>=128;
        if(occupied)run=0;else gap=max(gap,++run);
    }
    int height=b-t+1,width=r-l+1;
    if(width>height*32)return {};
    int dest=max(1,int(std::lround(56.*width/height)));
    auto values=resize<1>(mask,w,h,l,t,double(width)/dest,height/56.,dest,56);
    Crop o{dest+28,84,vector<uint8_t>((dest+28)*84,255),gap>=.22*height};
    for(int y=0;y<56;++y)for(int x=0;x<dest;++x)o.v[(y+14)*o.w+x+14]=255-values[y*dest+x];
    return o;
}
void dump(const string& path,int w,int h,const vector<uint8_t>& data,bool rgb){
    std::ofstream out(path,std::ios::binary);
    out<<(rgb?"P6\n":"P5\n")<<w<<" "<<h<<"\n255\n";
    out.write(reinterpret_cast<const char*>(data.data()),data.size());
    if(!out)throw Error("Не удалось записать "+path);
}
int parseTime(string s){
    std::erase(s,' ');
    if(s.size()!=4||s[1]!=':'||s[0]<'0'||s[0]>'3'||s[2]<'0'||s[2]>'5'||s[3]<'0'||s[3]>'9')return -1;
    int n=(s[0]-'0')*60+(s[2]-'0')*10+s[3]-'0';
    return n<=180?n:-1;
}
}
Image topBand(const Image& img){
    auto s=screen(img);
    if(!s)throw Error("Нужен вертикальный кадр iPhone без рамки.");
    return extract(img,*s,{0,0,800,280});
}
namespace {
// Local examples represent *pairs* of entire labels. Each grid cell stores
// quantized RGB, so a colourful symbol need not be in the OCR vocabulary.
constexpr int cols=64,rows=16;
constexpr char palette[]="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";
string fingerprint(const Image& img,Box box){
    string result;
    result.reserve(cols*rows);
    int low=765,high=0;
    for(int y=0;y<rows;++y)for(int x=0;x<cols;++x){
        int l=x*box.w/cols,t=y*box.h/rows;
        int r=max(l+1,(x+1)*box.w/cols),b=max(t+1,(y+1)*box.h/rows);
        int red=0,green=0,blue=0,n=(r-l)*(b-t);
        for(int j=t;j<b;++j)for(int i=l;i<r;++i){
            auto p=img.pixel(box.x+i,box.y+j);
            red+=p[0];green+=p[1];blue+=p[2];
        }
        int value=(red+green+blue)/n;
        low=min(low,value);high=max(high,value);
        result+=palette[(red/n>>6)*16+(green/n>>6)*4+(blue/n>>6)];
    }
    return high-low>=120?result:"";
}
double delta(const string& a,const string& b){
    if(a.size()!=cols*rows||b.size()!=a.size())return 1.;
    double changed=0,peak=0;
    std::array<double,cols> sums{};
    constexpr std::string_view codes(palette);
    for(int i=0;i<cols*rows;++i)if(a[i]!=b[i]){
        auto x=codes.find(a[i]),y=codes.find(b[i]);
        if(x==codes.npos||y==codes.npos)return 1.;
        int squared=0;
        for(int shift:{0,2,4}){
            int d=int((x>>shift)&3)-int((y>>shift)&3);
            squared+=d*d;
        }
        // Video chroma subsampling often pushes one channel across a bin.
        // A foreground/background swap contributes a much larger penalty.
        double cost=min(1.,squared/7.);
        changed+=cost;
        peak=max(peak,sums[i%cols]+=cost);
    }
    return .8*changed/a.size()+.2*peak/rows;
}
optional<pair<string,string>> recall(const Json& examples,const string& n,const string& c,bool replay){
    if(n.empty()||c.empty())return {};
    optional<pair<string,string>> found;
    for(size_t i=0;i<examples.size();++i){
        auto row=examples.at(i);
        if(row["replay"].yes()!=replay)continue;
        if(delta(n,row["n"].text())>.105||delta(c,row["c"].text())>.105)continue;
        auto labels=std::make_pair(clean(row["name"].text()),clean(row["clan"].text()));
        if(labels.first.empty()||labels.second.empty())continue;
        if(found&&*found!=labels)return {};
        found=labels;
    }
    return found;
}
}
Vision::Vision(const Options& o):folder(o.dump),examples(Json::array()),teaching(o.cmd=="learn"){
    clock=std::make_unique<Recognizer>(true);
    auto installed=clock->available();
    auto nickMode=o.nickLang.empty()?o.lang:o.nickLang;
    auto clanMode=o.clanLang.empty()?o.lang:o.clanLang;
    nick=std::make_unique<Recognizer>(installed,nickMode);
    clan=std::make_unique<Recognizer>(installed,clanMode);
    forceSolo=o.noClan;
    allowSolo=forceSolo||o.live||o.preview||o.cmd=="scan";
    std::shared_ptr<const NicknameNet> net;
    if(!teaching&&o.cmd!="demo"){
        auto root=fs::canonical("/proc/self/exe").parent_path();
        nick->enableNicknameModel(root/"models"/"best");
        if(!o.noNickModel&&(nickMode=="auto"||clanMode=="auto"))
            net=NicknameNet::loadOptional(root/"assets"/"nick.bin");
    }
    // Both worker threads share immutable weights, never a Tesseract session.
    nick->setLabelNet(net,false);
    clan->setLabelNet(net,true);
    language="LSTM · ник "+nick->description()+" · клан "+clan->description();
    if(!folder.empty()&&fs::create_directories(folder))chmod(folder.c_str(),0700);
    auto file=home()/"examples.json";
    if(o.cmd!="demo"&&!o.noExamples&&fs::exists(file)){
        examples=load(file,true);
        if(!examples.is(json_type_array))throw Error("Проверь формат examples.json.");
    }
}
Vision::~Vision()=default;
void Vision::learn(const Image& img,string name,string group,optional<Layout> boxes){
    if(!teaching)throw Error("Используй команду learn.");
    name=clean(name);group=clean(group);
    if(name.empty()||group.empty()||chars(name).size()>100||chars(group).size()>100)
        throw Error("Нужны точные подписи обеих строк.");
    read(img,0,boxes);
    if(sampleName.empty()||sampleClan.empty())throw Error("Не выделены обе строки. Проверь таймер и калибровку.");
    Json row=Json::object();
    row.put("n",Json::str(sampleName));row.put("c",Json::str(sampleClan));
    row.put("name",Json::str(name));row.put("clan",Json::str(group));
    row.put("replay",Json::num(sampleReplay));
    Json updated=Json::array();
    for(size_t i=0;i<examples.size();++i){
        auto old=examples.at(i);
        if(old["n"].text()==sampleName&&old["c"].text()==sampleClan&&old["replay"].yes()==sampleReplay)continue;
        updated.push(old);
    }
    if(updated.size()>=200)throw Error("Сохранено 200 примеров. Проверь examples.json.");
    updated.push(row);
    save(home()/"examples.json",updated);
    cout<<"Сохранён образец «"<<name<<"» / «"<<group<<"». Всего — "<<updated.size()<<".\n";
}
optional<Reading> Vision::read(const Image& img,int pass,optional<Layout> boxes,bool quick){
    labelsSeen=false;badgeRanks.clear();
    sampleName.clear();sampleClan.clear();
    pass%=3;
    auto s=screen(img);
    reason="Нужен портретный кадр телефона.";
    if(!s)return {};
    Image hud=extract(img,*s,{0,0,800,440});
    auto ribbons=bands(hud,{550,76,176,274},Ribbon,30,50,24,112);
    bool replay=false;
    int top=0;
    auto line=[&](Box b,Ink ink,int type,Recognizer& engine,int v){
        int scale=(v!=0||(type==1&&replay))?3:1;
        if(type==1&&s->width<720&&v==0)scale=replay?4:3;
        auto raw=extract(img,*s,b,scale);
        int shift=(v==1?-8:v==2?9:0);
        if(type==1)shift=(replay?2:0)+(v==1?-12:v==2?14:0);
        auto crop=prepare(raw,ink,shift,scale,v==1||type==1);
        if(!folder.empty()){
            string title=folder+"/"+(type==0?"nick":type==1?"clan":"clock");
            auto orig=extract(img,*s,b,1);
            dump(title+".ppm",orig.w,orig.h,orig.rgb,true);
            if(!crop.v.empty())dump(title+"-"+to_string(v)+".pgm",crop.w,crop.h,crop.v,false);
        }
        return type==2?engine.read(crop,v,quick):engine.readLabel(crop,v,quick);
    };
    auto readClock=[&](Box b,Ink ink){
        for(int v:{0,1}){
            int t=parseTime(line(b,ink,2,*clock,v).first);
            if(t>=0)return t;
        }
        return -1;
    };
    auto labels=[&](Box name,Box group,Ink kind,int t)->optional<Reading>{
        labelsSeen=true;
        bool solo=forceSolo||group.w==0;
        if(!solo&&useBadges&&!badges.empty()){
            int middle=(name.y+name.h/2+group.y+group.h/2)/2;
            if(replay)badgeRanks=badges.rank(hud,759,top+18,57);
            else badgeRanks=badges.rank(hud,22,middle,42);
        }
        constexpr Ink ci=ClanText;
        if(!solo&&(teaching||examples.size())){
            sampleName=fingerprint(hud,name);
            sampleClan=fingerprint(hud,group);
            sampleReplay=replay;
            if(teaching)return Reading{"sample","sample",t,replay};
            if(auto labels=recall(examples,sampleName,sampleClan,replay)){
                reason.clear();
                return Reading{labels->first,labels->second,t,replay,0,0,"образец","образец"};
            }
        }
        auto& ne=*nick;
        auto& ce=*clan;
        auto n=std::async(std::launch::async,[&]{
            auto result=line(name,kind,0,ne,pass);
            // Some replay names are yellow or red. Require a real text band,
            // so that a patch of arena background cannot replace the player.
            if(replay&&(result.second<40||letters(result.first).empty())){
                for(auto ink:{Gold,Red}){
                    auto rows=bands(hud,name,ink,13,name.h-1,2,6);
                    if(rows.empty())continue;
                    auto b=segment(hud,rows.back(),name.x,name.x+name.w,ink,true);
                    if(!b||b->x+b->w<name.x+name.w-40||b->w<25)continue;
                    auto alt=line(*b,ink,0,ne,pass);
                    if(!letters(alt.first).empty()&&alt.second>=result.second+12){
                        result=alt;break;
                    }
                }
            }
            return result;
        });
        auto [c,cc,cm,unused]=solo?Hit{}:line(group,ci,1,ce,pass);
        auto [a,nc,nm,alternative]=n.get();
        reason="Время видно, но ник или клан не читается.";
        if(!solo&&allowSolo&&c.empty()){
            // A failed decode with plenty of ink is an unreadable clan,
            // not evidence of an absent clan.
            solo=bands(hud,group,ci,5,group.h,1,3).empty();
        }
        if(!solo&&(c.empty()||chars(c).size()>100))return {};
        if(solo&&(a.empty()||chars(a).size()>100))return {};
        if(chars(a).size()>100)a="";
        reason=a.empty()?"Ник не читается.":"";
        return Reading{a,c,t,replay,nc,cc,nm,solo?"без строки":cm,solo,std::move(alternative)};
    };
    int mid=0;
    auto findClock=[&](Box right,Ink tone){
        auto clocks=bands(hud,right,tone,replay?21:14,replay?39:42);
        int expected=replay?31:25;
        std::stable_sort(clocks.begin(),clocks.end(),[&](auto a,auto b){
            return abs(a.h-expected)<abs(b.h-expected);
        });
        int tries=0;
        for(auto row:clocks){
            auto b=segment(hud,row,right.x,right.x+right.w,tone,true);
            if(!b||b->w<41||b->w>119)continue;
            int seconds=readClock(*b,tone);
            if(seconds>=0){mid=row.center();return seconds;}
            if(++tries==4)break;
        }
        return -1;
    };
    // A red patch alone does not identify a replay. Confirm a timer below
    // the ribbon before switching HUDs, even with manual live calibration.
    const double originalScale=s->sy;
    for(auto ribbon:ribbons){
        replay=true;
        const double factor=ribbon.h<38?844.*9/(390*16):1.;
        top=std::lround(ribbon.y*factor);
        if(factor!=1.){
            s->sy=originalScale/factor;
            hud=extract(img,*s,{0,0,800,540});
        }
        int seconds=findClock({664,top+73,125,102},Pale);
        if(seconds>=0){
            Box name{531,top-47,262,31},group{541,top+4,188,31};
            if(allowSolo&&(forceSolo||bands(hud,group,ClanText,5,31,1,3).empty()))
                return labels(name,{},Pale,seconds);
            return labels(name,group,Pale,seconds);
        }
        if(factor!=1.){
            s->sy=originalScale;
            hud=extract(img,*s,{0,0,800,440});
        }
        replay=false;
    }
    if(boxes){
        auto [a,c,k]=*boxes;
        reason="Проверь выделенный таймер или запусти reset-layout.";
        int t=readClock(k,Light);
        if(t<0)return {};
        int best=0;Ink selected=Light;
        for(auto kind:nameInks){
            int amt=0;
            for(int y=a.y;y<a.y+a.h;++y)for(int x=a.x;x<a.x+a.w;++x)
                amt+=intensity(hud.pixel(x,y),kind)>0;
            if(amt>best){best=amt;selected=kind;}
        }
        return labels(a,c,selected,t);
    }
    int seconds=findClock({690,0,109,280},Light);
    reason=ribbons.empty()?"Ожидаю кадр с таймером.":"Таймер не прочитан ни под лентой, ни в обычном бою.";
    if(seconds<0)return {};
    reason="Время видно. Ищу имя и клан слева.";
    Box left{46,0,446,280};
    auto groups=bands(hud,left,Light,10,28);
    std::stable_sort(groups.begin(),groups.end(),[&](auto a,auto b){
        return abs(a.center()-mid-9)<abs(b.center()-mid-9);
    });
    if(!forceSolo)for(auto row:groups){
        if(row.center()-mid<-12||row.center()-mid>29)continue;
        auto c=segment(hud,row,46,492,Light);
        if(!c||c->x>111)continue;
        for(auto kind:nameInks)for(auto name:bands(hud,left,kind,13,39)){
            int delta=row.center()-name.center(),gap=row.y-name.y-name.h;
            if(gap<2||gap>27||delta<19||delta>52)continue;
            auto n=segment(hud,name,46,492,kind,false,42);
            if(!n||abs(n->x-c->x)>33)continue;
            if(auto r=labels(*n,*c,kind,seconds))return r;
        }
    }
    if(allowSolo){
        Box area{5,max(0,mid-57),482,94};
        for(auto kind:nameInks){
            auto names=bands(hud,area,kind,14,39);
            std::stable_sort(names.begin(),names.end(),[&](auto a,auto b){
                return abs(a.center()-mid+10)<abs(b.center()-mid+10);
            });
            for(auto row:names){
                if(row.center()<mid-39||row.center()>mid+13)continue;
                auto b=segment(hud,row,area.x,area.x+area.w,kind,false,42);
                if(!b||b->x>115||b->w<19)continue;
                if(!forceSolo){
                    Box below{b->x,row.y+row.h+2,300,33};
                    if(!bands(hud,below,Light,7,33,1,4).empty())continue;
                }
                if(auto found=labels(*b,{},kind,seconds))return found;
            }
        }
        reason="Время видно. Ищу имя или уточняю строку клана.";
    }
    return {};
}
}

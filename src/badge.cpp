#include "badge.hpp"
namespace dl {
namespace {
fs::path location(){return fs::canonical("/proc/self/exe").parent_path()/"badgeprints.json";}
constexpr int norm=1024;
}
bool Badges::sample(const Image& im,int cx,int cy,int w,int h,Patch& p){
    // Leave out the rim, top corners and lower ribbons. The in-game league
    // decoration differs from the catalogue artwork. Pool four subsamples.
    int sum=0,square=0,used=0,c=count;
    int x0[13],x1[13],y0[13],y1[13];
    for(int k=0;k<13;++k){
        auto at=[&](int center,int size,int limit,int sign){
            return std::clamp(center+int(std::lround((4*(k-6)+sign)*size/80.)),0,limit-1);
        };
        x0[k]=at(cx,w,im.w,-1); x1[k]=at(cx,w,im.w,1);
        y0[k]=at(cy,h,im.h,-1); y1[k]=at(cy,h,im.h,1);
    }
    for(int y=0;y<13;++y)for(int x=0;x<13;++x){
        int i=y*13+x;
        if(std::abs(x-6)+2*std::abs(y-6)>15){
            p[i]=-1;
            if(!(y%2||x%2))for(int j=0;j<3;++j)p[c++]=0;
            continue;
        }
        auto a=im.pixel(x0[x],y0[y]),b=im.pixel(x1[x],y0[y]);
        auto d=im.pixel(x0[x],y1[y]),e=im.pixel(x1[x],y1[y]);
        int rgb[3];
        for(int j=0;j<3;++j)rgb[j]=(a[j]+b[j]+d[j]+e[j]+2)/4;
        if(!(y%2||x%2))for(int channel:rgb)p[c++]=channel;
        int l=(rgb[0]*3+rgb[1]*4+rgb[2])/8;
        p[i]=l;sum+=l;square+=l*l;++used;
    }
    double mean=double(sum)/used;
    double energy=square-mean*sum;
    if(energy<used*9*9)return false;
    double gain=norm/std::sqrt(energy);
    for(int i=0;i<count;++i)p[i]=p[i]<0?0:std::lround((p[i]-mean)*gain);
    return true;
}
void Badges::add(int id,const Image& img){
    if(img.w<12||img.h<12||img.rgb.size()!=size_t(3)*img.w*img.h)throw Error("Некорректный эталон эмблемы.");
    Patch p{};
    if(sample(img,img.w/2,img.h/2,img.w,img.h,p))refs.emplace_back(id,p);
}
size_t Badges::build(const fs::path& manifest,const fs::path& dir){
    refs.clear();
    auto entries=load(manifest);
    if(!entries.size()||entries.size()>1024||!fs::is_directory(dir))throw Error("Нет списка или папки с эмблемами.");
    map<string,fs::path> paths;
    for(auto& f:fs::directory_iterator(dir))
        if(f.is_regular_file()&&!f.is_symlink()&&fold(f.path().extension())==".png")paths[fold(f.path().stem())]=f.path();
    for(size_t n=0;n<entries.size();++n){
        if(stop)throw Error("Остановлено.");
        auto j=entries.at(n);
        auto it=paths.find(fold(j["name"].text()));
        auto id=j["id"].number();
        if(id<=0||id>2147483647||it==paths.end())continue;
        add(int(id),still(it->second));
        if(refs.size()%50==0)cout<<"Эмблем подготовлено — "<<refs.size()<<std::endl;
    }
    if(refs.empty()||stop)throw Error("Не удалось сопоставить эмблемы. База игроков не требуется.");
    auto out=Json::array();
    for(auto& [id,p]:refs){
        auto row=Json::array();row.push(Json::num(id));
        for(auto v:p)row.push(Json::num(v));
        out.push(row);
    }
    auto doc=Json::object();doc.put("version",Json::num(2));doc.put("templates",out);
    save(location(),doc);
    return refs.size();
}
size_t Badges::loadLocal(){
    refs.clear();
    if(!fs::exists(location()))return 0;
    auto doc=load(location(),false,4096*1024);
    auto entries=doc["templates"];
    if(doc["version"].number()!=2||entries.size()>1024||!entries.size())
        throw Error("Обнови badgeprints.json из того же архива или запусти ./prepare-badges.sh");
    vector<pair<int,Patch>> items;
    set<int> seen;
    for(size_t n=0;n<entries.size();++n){
        auto row=entries.at(n);
        Patch p{};
        auto id=row.at(0).number();
        if(row.size()!=p.size()+1||id<1||id>2147483647||!seen.insert(int(id)).second)
            throw Error("Проверь badgeprints.json.");
        for(size_t i=0;i<p.size();++i){
            auto v=row.at(i+1);
            if(!v.is(json_type_int)||(i<count?(std::abs(double(v.number()))>norm):(v.number()<0||v.number()>255)))
                throw Error("Проверь данные эмблемы.");
            p[i]=int16_t(v.number());
        }
        items.emplace_back(int(id),p);
    }
    refs=std::move(items);return refs.size();
}
vector<int> Badges::rank(const Image& hud,int cx,int cy,int width)const{
    if(empty()||width<12||hud.w<width||hud.h<width||cx<0||cy<0||cx>=hud.w||cy>=hud.h)return {};
    vector<float> best(refs.size(),1e5f);
    int delta=max(1,int(std::lround(width*.05)));
    for(int u=-2;u<=2;u++)for(int v=-2;v<=2;v++)for(int size:{72,82,91,100,110,121}){
        Patch p;
        int w=(width*size+50)/100;
        if(!sample(hud,cx+u*delta,cy+v*delta,w,(w*119+50)/100,p))continue;
        for(size_t i=0;i<refs.size();++i){
            const auto& t=refs[i].second;
            int dot=0,dist=0;
            for(int j=0;j<count;++j)dot+=p[j]*t[j];
            // Zero-mean normalized cross-correlation disambiguates similar colours.
            float cost=.60f*(1.f-dot/float(norm*norm));
            if(cost>=best[i]||cost>.68f)continue;
            for(int j=count;j<count+colors;++j){
                int d=p[j]-t[j];dist+=d*d;
            }
            cost+=.40f*std::sqrt(dist/float(colors))/80.f;
            best[i]=min(best[i],cost);
        }
    }
    vector<pair<float,int>> hits;
    for(size_t i=0;i<best.size();++i)if(best[i]<.68f)hits.emplace_back(best[i],refs[i].first);
    std::sort(hits.begin(),hits.end());
    vector<int> result;
    for(auto& [value,id]:hits)if(result.size()<3&&value<=hits.front().first+.17f)result.push_back(id);
    return result;
}
void BadgeVotes::add(const string& clan,const vector<int>& ids,double stamp){
    auto k=clanKey(clan);
    if(k.empty()||key!=k||stamp<last||stamp-last>1.5)reset();
    key=k;last=stamp;
    recent.push_back(ids);
    if(recent.size()>4)recent.pop_front();
}
int BadgeVotes::confirmed(const string& clan)const{
    if(key.empty()||key!=clanKey(clan)||recent.size()<2)return 0;
    const auto& latest=recent.back();
    if(latest.size()!=1||recent[recent.size()-2]!=latest)return 0;
    return latest.front();
}
vector<int> BadgeVotes::best(const string& clan)const{
    if(key.empty()||key!=clanKey(clan))return {};
    map<int,int> votes;
    for(auto& row:recent)
        for(size_t k=0;k<row.size()&&k<3;++k)votes[row[k]]+=k==0?5:k==1?2:1;
    vector<pair<int,int>> ranked;
    for(auto& [id,score]:votes)ranked.emplace_back(-score,id);
    std::sort(ranked.begin(),ranked.end());
    vector<int> result;
    for(auto& [score,id]:ranked)if(result.size()<3&&score*5<=ranked.front().first)result.push_back(id);
    return result;
}
}

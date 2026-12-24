#include "multilingual.hpp"
#include "nickname.hpp"
#include <tesseract/capi.h>
#include <omp.h>
#include <sstream>
namespace dl {
const vector<pair<string,string>>& gameLanguages(){
    static const vector<pair<string,string>> languages={
        {"eng","английский"},{"ara","арабский"},{"nld","нидерландский"},
        {"fin","финский"},{"fra","французский"},{"deu","немецкий"},
        {"ind","индонезийский"},{"ita","итальянский"},{"jpn","японский"},
        {"kor","корейский"},{"msa","малайский"},{"nor","норвежский (букмол)"},
        {"fas","персидский"},{"por","португальский"},{"rus","русский"},
        {"chi_sim","китайский упрощённый"},{"spa","испанский"},{"tha","тайский"},
        {"chi_tra","китайский традиционный"},{"tur","турецкий"},{"vie","вьетнамский"}
    };
    return languages;
}
static vector<string> split(const string& s){
    std::istringstream input(s);
    vector<string> out;
    string l;
    if(s.empty()||s.back()=='+')throw Error("Пустой код языка.");
    while(std::getline(input,l,'+')){
        if(l.empty()||l.size()>40||l.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")!=string::npos
                ||l=="osd"||l=="equ")throw Error("Неверный код модели. Посмотри ./decklens languages");
        if(std::find(out.begin(),out.end(),l)==out.end())out.push_back(l);
    }
    return out;
}
vector<string> languageGroups(const set<string>& available,const string& mode){
    if(mode!="auto"&&mode!="all"){
        auto options=split(mode);
        for(auto& lang:options)if(!available.count(lang))
            throw Error("Нет модели "+lang+". Проверь ./decklens languages");
        return {join(options,"+")};
    }
    if(!available.count("eng"))throw Error("Для таймера нужен tesseract-data-eng.");
    vector<string> missing;
    for(auto& [code,name]:gameLanguages())if(!available.count(code))missing.push_back("tesseract-data-"+code);
    if(mode=="all"&&!missing.empty())throw Error("Для --lang all установи модели командой\nsudo pacman -S --needed "+join(missing," "));
    vector<string> out;
    // Keep the number of languages in one Tesseract decoder small. Experiments
    // with an explicit language combination can still use --nick-lang a+b.
    for(string spec:{"eng+rus","jpn+chi_sim+chi_tra","kor","ara+fas","tha",
                     "fra+spa+ita+por","deu+fin+nor+nld","vie+tur+ind+msa"}){
        vector<string> present;
        for(auto& code:split(spec))if(available.count(code))present.push_back(code);
        if(!present.empty())out.push_back(join(present,"+"));
    }
    return out;
}
static set<string> strings(char** array){
    set<string> result;
    for(int i=0;array&&array[i];++i)result.insert(array[i]);
    if(array)TessDeleteTextArray(array);
    return result;
}
class Model {
    std::unique_ptr<TessBaseAPI,decltype(&TessBaseAPIDelete)> t{TessBaseAPICreate(),TessBaseAPIDelete};
public:
    explicit Model(const string& lang,bool digits,const string& path={}){
        omp_set_num_threads(1);
        // OEM_LSTM_ONLY. Fail explicitly if a requested model lacks a neural decoder.
        if(!t||TessBaseAPIInit2(t.get(),path.empty()?nullptr:path.c_str(),lang.c_str(),static_cast<TessOcrEngineMode>(1))!=0)
            throw Error("Не удалось загрузить модель Tesseract LSTM "+lang);
        auto present=strings(TessBaseAPIGetLoadedLanguagesAsVector(t.get()));
        for(auto& l:split(lang))if(!present.count(l))throw Error("Tesseract пропустил модель "+l);
        TessBaseAPISetPageSegMode(t.get(),static_cast<TessPageSegMode>(7));
        if(digits)TessBaseAPISetVariable(t.get(),"tessedit_char_whitelist","0123456789:");
    }
    set<string> available(){return strings(TessBaseAPIGetAvailableLanguagesAsVector(t.get()));}
    Hit read(const Crop& c,const string& group,bool raw=false){
        if(c.v.empty())return {};
        omp_set_num_threads(1);
        TessBaseAPISetPageSegMode(t.get(),static_cast<TessPageSegMode>(raw?13:7));
        TessBaseAPISetImage(t.get(),c.v.data(),c.w,c.h,1,c.w);
        TessBaseAPISetSourceResolution(t.get(),300);
        std::unique_ptr<char,decltype(&TessDeleteText)> txt(TessBaseAPIGetUTF8Text(t.get()),TessDeleteText);
        if(!txt)return {};
        auto s=clean(txt.get());
        if(!c.gap)std::erase(s,' ');
        return {s,TessBaseAPIMeanTextConf(t.get()),group};
    }
};
Recognizer::Recognizer(bool timer):groups{"eng"},digits(timer){
    loaded["eng"]=std::make_unique<Model>("eng",digits);
}
Recognizer::Recognizer(const set<string>& installed,const string& mode):
    groups(languageGroups(installed,mode)),automatic(mode=="auto"){
    loaded[groups.front()]=std::make_unique<Model>(groups.front(),false);
}
Recognizer::~Recognizer()=default;
set<string> Recognizer::available(){return loaded.at(groups.front())->available();}
string Recognizer::description()const{
    string suffix=precise?" + best("+preciseGroup+")":"";
    if(specialist)suffix+=clanLabel?" + clan/ctc":" + nick/ctc";
    if(groups.size()==1)return groups.front()+suffix;
    size_t count=0;
    for(auto& g:groups)count+=split(g).size();
    return string(automatic?"auto":"all")+" ("+to_string(count)+"/21)"+suffix;
}
Hit Recognizer::run(const string& group,const Crop& crop){
    auto& p=loaded[group];
    if(!p)p=std::make_unique<Model>(group,digits);
    return p->read(crop,group);
}
static double quality(const Hit& h){
    if(h.first.empty())return -1000;
    auto u=chars(h.first);
    auto n=chars(letters(h.first)).size();
    // A symbol-only result can be correct. It needs repeated support before
    // automatic identification and is not a reason to discard a whole line.
    double penalty=n==0?14:(n*2<u.size()?9:0);
    if(u.size()>40)penalty+=30;
    return h.second-penalty;
}
Hit Recognizer::read(const Crop& crop,int pass,bool quick){
    if(crop.v.empty())return {};
    string primary=groups.front();
    if(automatic&&pass==1&&primary=="eng+rus")primary="eng";
    Hit first=run(primary,crop);
    if(groups.size()==1||digits||(quick&&automatic))return first;
    vector<Hit> candidates{first};
    auto consider=[&](const string& g){
        if(!g.empty()&&g!=primary)candidates.push_back(run(g,crop));
    };
    if(automatic)consider(preferred);
    double top=quality(first);
    for(auto& h:candidates)top=max(top,quality(h));
    bool unstable=!last.empty()&&fold(first.first)!=last;
    // Escalate each field separately, remember the best group on future frames.
    // In 'all' mode always evaluate every installed game group.
    if(!automatic||((top<78||unstable)&&remaining<=0)){
        for(auto& group:groups)if(!automatic||group!=preferred)consider(group);
        remaining=2;
    }else if(remaining>0)--remaining;
    map<string,int> votes;
    for(auto& h:candidates)if(!h.first.empty())++votes[fold(h.first)];
    double best=-1e9;
    Hit chosen;
    for(auto& h:candidates){
        string key=fold(h.first);
        double value=quality(h)+2*min(3,votes[key]-1)+(!key.empty()&&last==key?3:0);
        if(value>best){best=value;chosen=h;}
    }
    last=fold(chosen.first);
    if(automatic&&chosen.source!=primary)preferred=chosen.source;
    else if(automatic&&chosen.second>=86)preferred.clear();
    return chosen;
}
// Read large spaces both in the original image and with narrower blank columns.
// Punctuation, combining marks, dots and all ink are retained.
static Crop closeGaps(const Crop& in){
    if(!in.gap||in.w<40||in.h<20)return {};
    int left=-1,run=0,gaps=0;
    vector<int> columns;
    for(int x=0;x<in.w;++x){
        bool ink=false;
        for(int y=0;y<in.h&&!ink;++y)ink=in.v[y*in.w+x]<192;
        if(!ink){++run;continue;}
        int n=run;
        if(left>=0&&run>=11){n=4;++gaps;}
        for(int j=x-n;j<x;++j)columns.push_back(j);
        columns.push_back(x);left=x;run=0;
    }
    for(int x=in.w-run;x<in.w;x++)columns.push_back(x);
    if(gaps<2)return {};
    Crop out{int(columns.size()),in.h,vector<uint8_t>(columns.size()*in.h),false};
    for(int y=0;y<in.h;y++)for(int x=0;x<out.w;x++)
        out.v[y*out.w+x]=in.v[y*in.w+columns[x]];
    return out;
}
void Recognizer::enableNicknameModel(const fs::path& dir){
    if(!fs::is_directory(dir))return;
    vector<string> available;
    for(auto& lang:split(groups.front()))
        if(fs::is_regular_file(dir/(lang+".traineddata")))available.push_back(lang);
    if(available.empty())return;
    preciseGroup=join(available,"+");
    try{precise=std::make_unique<Model>(preciseGroup,false,dir.string());}
    catch(const Error& e){cerr<<e.what()<<" Продолжаю с основной моделью.\n";}
}
void Recognizer::setLabelNet(std::shared_ptr<const NicknameNet> net,bool clan){
    clanLabel=clan;
    if(automatic&&!digits)specialist=std::move(net);
}
// A round separator should remain a separator. Ask a second reader only
// when a well-separated, asymmetric stroke contradicts the CTC bullet.
static bool brokenLetter(const Crop& crop,const std::u32string& text,size_t gap){
    if(gap==text.npos||gap<2||gap+2>=text.size())return false;
    for(size_t i=0;i<text.size();++i)
        if(i!=gap&&(text[i]<U'a'||text[i]>U'z'))return false;
    vector<pair<int,int>> runs;
    for(int x=0;x<crop.w;++x){
        bool ink=false;
        for(int y=0;y<crop.h&&!ink;++y)ink=crop.v[y*crop.w+x]<128;
        if(!ink)continue;
        if(runs.empty()||x-runs.back().second>2)runs.emplace_back(x,x);
        runs.back().second=x;
    }
    if(runs.size()!=text.size())return false;
    auto [left,right]=runs[gap];
    int total=0,different=0;
    for(int y=0;y<crop.h;++y)for(int x=left;x<=right;++x){
        if(crop.v[y*crop.w+x]>=128)continue;
        ++total;
        different+=crop.v[y*crop.w+left+right-x]>=128;
    }
    return total>=40&&different*3>total;
}
Hit Recognizer::readLabel(const Crop& crop,int pass,bool quick){
    auto fallback=[&]{return clanLabel?read(crop,pass,quick):readTessName(crop,pass,quick);};
    if(!specialist||crop.v.empty())return fallback();
    auto learned=specialist->read(crop,pass);
    if(learned.source=="nick/han"||learned.source=="nick/kor"){
        // A character outside our small alphabet needs a full script model.
        // This also applies to the first, time-sensitive frames of a stream.
        for(auto& group:groups){
            bool matches=learned.source=="nick/kor"?group=="kor":
                         group.find("chi_")!=string::npos||group.starts_with("jpn");
            if(matches){
                auto decoded=run(group,crop);
                if(!decoded.first.empty())return decoded;
            }
        }
    }
    if(learned.first.empty()||chars(learned.first).size()>16)return fallback();
    if(clanLabel)learned.source=learned.source=="nick/cjk"?"clan/cjk":"clan/ctc";
    if(clanLabel&&learned.first.find("•")!=string::npos){
        auto text=chars(clanKey(learned.first));
        auto gap=text.find(U'•');
        if(brokenLetter(crop,text,gap)){
            auto check=run("eng",crop);
            auto word=chars(nickKey(check.first));
            if(check.second>=80&&word.size()==text.size()&&word[gap]>=U'a'&&word[gap]<=U'z'){
                text[gap]=word[gap];
                if(text==word){
                    check.source="clan/ctc+eng";
                    return check;
                }
            }
        }
    }
    // A filled CJK run already cleared both the similarity and class-margin
    // gates. Its weakest glyph score is not a Tesseract line confidence.
    if(learned.source.ends_with("/cjk")||learned.second>=90)return learned;
    auto standard=fallback();
    if(nickKey(standard.first)==nickKey(learned.first)){
        learned.second=max(standard.second,learned.second);
        return learned;
    }
    if(quality(standard)<=quality(learned))return learned;
    // The scores of the two decoders are not calibrated against one another.
    // Keep a credible CTC reading for multi-frame profile verification only.
    if(!clanLabel&&learned.second>=75)standard.alternative=learned.first;
    return standard;
}
Hit Recognizer::readTessName(const Crop& crop,int pass,bool quick){
    if(crop.v.empty())return {};
    auto normal=read(crop,pass,quick);
    auto compact=closeGaps(crop);
    bool compressed=!compact.v.empty();
    // Fast high-confidence results are left alone. Escalate only weak,
    // inconsistent or widely spaced names. Never alter the clock or clan.
    if(!compressed&&quality(normal)>=80&&pass!=2)return normal;
    if(!compressed&&quick&&pass==0&&quality(normal)>=45)return normal;
    auto& candidate=compressed?compact:crop;
    string language=normal.source.empty()?groups.front():normal.source;
    auto model=loaded.find(language);
    if(model==loaded.end())return normal;
    auto best=normal;
    auto compare=[&](Hit h,double bias){
        if(h.first.empty())return;
        if(nickKey(best.first)==nickKey(h.first)){
            best.second=max(best.second,h.second);
            return;
        }
        if(best.first.empty()||quality(h)+bias>quality(best))best=std::move(h);
    };
    if(compressed||quality(normal)<55||pass==2){
        bool raw=pass==2||!compressed;
        compare(model->second->read(candidate,language+(raw?"/raw":"/compact"),raw),compressed?5:-3);
    }
    if(precise&&!quick&&(pass==2||quality(best)<65)&&
       (language==groups.front()||language==preciseGroup||language=="eng")){
        compare(precise->read(candidate,preciseGroup+"/best"),2);
    }
    return best;
}
void listLanguages(){
    Recognizer timer(true);
    auto found=timer.available();
    vector<string> packages,more;
    set<string> wanted;
    for(auto& [code,name]:gameLanguages()){
        bool ok=found.count(code);
        wanted.insert(code);
        cout<<(ok?"  +  ":"  -  ")<<code<<"  "<<name<<'\n';
        if(!ok)packages.push_back("tesseract-data-"+code);
    }
    cout<<"Найдено моделей игры — "<<wanted.size()-packages.size()<<"/"<<wanted.size()<<"\n";
    for(auto& code:found)if(!wanted.count(code)&&code!="osd"&&code!="equ")more.push_back(code);
    if(!more.empty())cout<<"Дополнительные модели — "<<join(more,", ")<<'\n';
    if(!packages.empty())cout<<"Установка недостающих пакетов в Arch\nsudo pacman -S --needed "<<join(packages," ")<<'\n';
}
}

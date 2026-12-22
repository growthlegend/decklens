#include "multilingual.hpp"
#include "nickname.hpp"

// Read the single-channel PGM files emitted by tools/render_nicks.py directly.
// Invoking an image decoder in a separate process would distort per-name timings.
using namespace dl;
static Crop sample(const fs::path& path){
    std::ifstream in(path,std::ios::binary);
    string magic;int w=0,h=0,peak=0;
    if(!(in>>magic>>w>>h>>peak)||magic!="P5"||h!=84||w<28||w>2048||peak!=255||in.get()!='\n')
        throw Error("Invalid sample "+path.string());
    Crop crop{w,h,vector<uint8_t>(size_t(w*h))};
    if(!in.read(reinterpret_cast<char*>(crop.v.data()),w*h))throw Error("Truncated sample");
    int run=0;
    for(int x=14;x<w-14;++x){
        bool occupied=false;
        for(int y=14;y<h-14;++y)if(crop.v[y*w+x]<128){occupied=true;break;}
        run=occupied?0:run+1;
        if(run>=13)crop.gap=true;
    }
    return crop;
}
int main(int argc,char** argv){
    try{
        if(argc!=4&&(argc!=5||string(argv[3])!="combined"))throw Error("nick-eval DIRECTORY SPLIT MODEL|tesseract|combined [WEIGHTS]");
        const fs::path dir=argv[1];
        const string split=argv[2],model=argv[3];
        std::ifstream labels(dir/(split+".tsv"));
        if(!labels)throw Error("No sample labels");
        string group,font,name;
        std::unique_ptr<NicknameNet> net;
        std::unique_ptr<Recognizer> baseline;
        if(model=="tesseract"||model=="combined"){
            Recognizer timer(true);
            baseline=std::make_unique<Recognizer>(timer.available(),"auto");
            if(model=="combined"){
                baseline->setLabelNet(NicknameNet::loadOptional(argc==5?argv[4]:"assets/nick.bin"),false);
                if(baseline->description().find("nick/ctc")==string::npos)throw Error("Missing nickname model");
            }
        }else net=std::make_unique<NicknameNet>(model);
        size_t row=0;
        while(std::getline(labels,group,'\t')&&std::getline(labels,font,'\t')&&std::getline(labels,name)){
            auto crop=sample(dir/split/(to_string(row++)+".pgm"));
            auto start=now();
            auto hit=baseline?baseline->readLabel(crop,0,false):net->read(crop);
            auto micros=std::lround((now()-start)*1e6);
            cout<<group<<'\t'<<name<<'\t'<<hit.first<<'\t'<<hit.second<<'\t'<<micros
                <<'\t'<<(nickKey(hit.first)==nickKey(name))<<'\t'<<(hit.first==name)<<'\t'<<hit.source<<'\n';
        }
        if(!row)throw Error("No samples");
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}

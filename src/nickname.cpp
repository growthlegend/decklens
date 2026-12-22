#include "nickname.hpp"
#include "cjk.hpp"
#include "ocr_math.hpp"
#include <cstring>

namespace dl {
namespace {
using ocr::resample,ocr::readNumbers;
constexpr int height=24,margin=8,maxWidth=384;
struct Layer {
    int in,out,kernel,stride,dilation=1;
    vector<float> bias{},weights{};
    void run(const vector<float>& x,int width,vector<float>& y,bool relu)const{
        int steps=(width+stride-1)/stride;
        y.resize(steps*out);
        for(int t=0;t<steps;++t)std::copy(bias.begin(),bias.end(),y.data()+t*out);
        for(int k=0;k<kernel;++k)for(int t=0;t<steps;++t){
            int pos=t*stride+(k-kernel/2)*dilation;
            if(pos<0||pos>=width)continue;
            auto* dst=y.data()+t*out;
            for(int i=0;i<in;++i){
                float value=x[pos*in+i];
                if(value==0)continue;
                auto* weight=weights.data()+(k*in+i)*out;
                #pragma omp simd
                for(int j=0;j<out;++j)dst[j]+=value*weight[j];
            }
        }
        if(relu)for(float& v:y)v=max(0.f,v);
    }
};
int features(const Crop& crop,int shift,vector<float>& values){
    if(crop.h!=84||crop.w<=28||crop.w>2048||crop.v.size()!=size_t(crop.w*crop.h))return 0;
    int body=crop.w-28;
    int target=max(1,int(std::lround(double(body)*height/56)));
    int visible=target+2*margin;
    if(visible>maxWidth)return 0;
    // Preserve the zero context seen in training without processing a full
    // 384px row for short nicknames. The receptive field has radius 46.
    int width=min(maxWidth,visible+48);
    vector<float> vertical(body*height);
    resample(56,height,[&](int row,int y,float weight){
        auto* line=crop.v.data()+(14+row)*crop.w+14;
        for(int x=0;x<body;++x)vertical[x*height+y]+=weight*(255-line[x])/255.f;
    });
    values.assign(width*height,0);
    resample(body,target,[&](int col,int x,float weight){
        for(int y=0;y<height;++y)values[(x+margin+shift)*height+y]+=weight*vertical[col*height+y];
    });
    return visible;
}
Hit decode(const vector<float>& logits,int steps,const std::u32string& alphabet,
           const Crop& crop,int shift,const CjkGlyphs* glyphs){
    const int count=int(alphabet.size())+1;
    int previous=0;
    std::u32string result;
    vector<float> probabilities,centers;
    int start=0;
    for(int t=0;t<steps;++t){
        auto* scores=logits.data()+t*count;
        int index=int(std::max_element(scores,scores+count)-scores);
        if(index){
            float denom=0;
            for(int j=0;j<count;++j)denom+=std::exp(scores[j]-scores[index]);
            if(previous!=index){
                result.push_back(alphabet[index-1]);
                probabilities.push_back(1/denom);
                start=t;centers.push_back(0);
            }else probabilities.back()=max(probabilities.back(),1/denom);
            // The two strided convolutions advance four columns per CTC step.
            centers.back()=(start+t)*2+.5f-margin-shift;
        }
        previous=index;
    }
    if(result.empty()||result.size()>32)return {};
    float total=0,weakest=1;
    for(float p:probabilities){total+=p;weakest=min(weakest,p);}
    int confidence=int(std::lround(100*(.7f*total/probabilities.size()+.3f*weakest)));
    // Private-use codes are routing decisions. Never return them as text.
    if(result.find_first_of(U"\ue001\ue002")!=result.npos){
        if(glyphs){
            int body=crop.w-28;
            int width=max(1,int(std::lround(double(body)*height/56)));
            for(float& x:centers)x=x*body/width;
            if(auto hit=glyphs->complete(crop,result,centers,confidence))return *hit;
        }
        return {"",0,result.find(U'\ue001')!=result.npos?"nick/han":"nick/kor"};
    }
    // Arabic-only training examples are encoded in visual order.
    if(std::all_of(result.begin(),result.end(),[](char32_t c){
        return c==U' '||(c>=0x0600&&c<=0x06ff);
    }))std::reverse(result.begin(),result.end());
    return {clean(utf8(result)),confidence,"nick/ctc"};
}
}
struct NicknameNet::Impl {
    std::u32string alphabet;
    vector<Layer> layers;
    std::unique_ptr<CjkGlyphs> glyphs;
    Impl(const fs::path& path,const fs::path& cjk){
        ocr::checkFormat();
        std::ifstream file(path,std::ios::binary);
        char magic[8];uint32_t count=0;
        readNumbers(file,magic,8);
        readNumbers(file,&count,1);
        if(std::memcmp(magic,"DLNICK02",8)!=0||count<2||count>2048)throw Error("Неверный формат модели ника.");
        set<uint32_t> seen;
        for(uint32_t n=0;n<count;++n){
            uint32_t cp=0;readNumbers(file,&cp,1);
            if(cp<32||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)||!seen.insert(cp).second)
                throw Error("Некорректный алфавит модели ника.");
            alphabet.push_back(cp);
        }
        if(!seen.contains(0xe001)||!seen.contains(0xe002))throw Error("В модели ника отсутствуют служебные символы.");
        layers={{24,96,5,2},{96,128,5,2},{128,192,5,1},{192,192,5,1,2},{192,192,3,1,4},{192,int(count)+1,1,1}};
        for(auto& layer:layers){
            ocr::readWeights(file,layer.bias,layer.out);
            ocr::readWeights(file,layer.weights,layer.in*layer.out*layer.kernel);
        }
        ocr::checkEnd(file);
        std::error_code ec;
        if(!cjk.empty()&&fs::is_regular_file(cjk,ec)){
            try{glyphs=std::make_unique<CjkGlyphs>(cjk);}
            catch(const Error& e){cerr<<e.what()<<" Редкие знаки прочитает Tesseract.\n";}
        }
    }
};
NicknameNet::NicknameNet(const fs::path& path,const fs::path& cjk):impl(std::make_unique<Impl>(path,cjk)){}
std::shared_ptr<const NicknameNet> NicknameNet::loadOptional(const fs::path& file){
    std::error_code ec;
    if(!fs::is_regular_file(file,ec))return {};
    try{return std::make_shared<const NicknameNet>(file,file.parent_path()/"cjk.bin");}
    catch(const Error& e){cerr<<e.what()<<" Продолжаю с Tesseract.\n";return {};}
}
NicknameNet::~NicknameNet()=default;
Hit NicknameNet::read(const Crop& crop,int pass)const{
    auto infer=[&](int shift)->Hit{
        vector<float> x,y;
        int visible=features(crop,shift,x);
        if(!visible)return {};
        for(auto& layer:impl->layers){
            layer.run(x,int(x.size())/layer.in,y,&layer!=&impl->layers.back());
            x.swap(y);
        }
        return decode(x,(visible+3)/4,impl->alphabet,crop,shift,impl->glyphs.get());
    };
    // Offset successive frames inside the blank margin to avoid locking
    // the same letter onto a bad stride boundary. Retry only weak CTC lines.
    int first=pass==1?-1:pass==2?1:0;
    auto answer=infer(first);
    if(answer.source=="nick/ctc"&&answer.second<90){
        for(int shift:{0,-1,1})if(shift!=first){
            auto next=infer(shift);
            if(next.source=="nick/ctc"&&next.second>answer.second)answer=std::move(next);
        }
    }
    return answer;
}
}

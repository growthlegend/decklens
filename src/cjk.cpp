#include "cjk.hpp"
#include "ocr_math.hpp"
#include <cstring>
namespace dl {
namespace {
constexpr int features=128,hanCount=0x9fa6-0x4e00,korCount=0xd7a4-0xac00,classes=hanCount+korCount;
struct Conv {
    int in,out,stride;
    vector<float> bias{},weights{};
    void run(const vector<float>& x,int width,vector<float>& y)const{
        int edge=width/stride;
        y.resize(edge*edge*out);
        for(int p=0;p<edge*edge;++p)std::copy(bias.begin(),bias.end(),y.data()+p*out);
        for(int ky=0;ky<3;++ky)for(int kx=0;kx<3;++kx){
            auto kernel=weights.data()+(ky*3+kx)*in*out;
            for(int r=0;r<edge;++r)for(int c=0;c<edge;++c){
                int row=r*stride+ky-1,col=c*stride+kx-1;
                if(row<0||col<0||row>=width||col>=width)continue;
                auto* dst=y.data()+(r*edge+c)*out;
                auto* src=x.data()+(row*width+col)*in;
                for(int i=0;i<in;++i){
                    float value=src[i];
                    if(value==0)continue;
                    auto* weight=kernel+i*out;
                    #pragma omp simd
                    for(int j=0;j<out;++j)dst[j]+=value*weight[j];
                }
            }
        }
        for(float& v:y)v=max(0.f,v);
    }
};
bool marker(char32_t c){return c==0xe001||c==0xe002;}
bool fullWidth(char32_t c){
    return marker(c)||(c>=0x3040&&c<=0x30ff)||(c>=0x4e00&&c<0xa000)||(c>=0xac00&&c<0xd7a4);
}
// Fit a constant pitch only inside each uninterrupted East Asian run.
// The CTC peaks are coarse anchors. Prefer boundaries crossing blank columns
// over cuts through strokes, even when letters, brackets or spaces flank a run.
struct Grid {
    double left=0,pitch=0;
    int cut(int i)const{return int(std::lround(left+pitch*i));}
};
Grid locate(const Crop& crop,const vector<float>& centers,int begin,int end){
    int width=crop.w-28,n=end-begin;
    if(!begin&&end==int(centers.size()))return {0,double(width)/n};
    vector<int> ink(width);
    for(int y=14;y<70;++y)for(int x=0;x<width;++x)
        ink[x]+=crop.v[y*crop.w+14+x]<128;
    int left=std::lround(centers[begin]),right=std::lround(centers[end-1]);
    int first=begin?max(0,left-44):0,last=begin?min(width,left-5):0;
    int low=end==int(centers.size())?width:max(0,right+14);
    int high=end==int(centers.size())?width:min(width,right+54);
    double best=1e9;
    Grid grid;
    for(int l=first;l<=last;++l)for(int r=low;r<=high;++r){
        double pitch=double(r-l)/n;
        if(pitch<36||pitch>82)continue;
        double cost=std::pow((pitch-56)/12,2);
        for(int i=0;i<n;++i){
            // Calibration on the development split places a marker's peak
            // about five pixels left of centre on a 56-pixel-high line.
            double shift=l+(i+.5)*pitch-centers[i+begin]-5;
            cost+=shift*shift/81;
        }
        Grid candidate{double(l),pitch};
        for(int i=0;i<=n;++i){
            int x=candidate.cut(i);
            if(x>0&&x<width)cost+=.15*(ink[x]+ink[x-1]);
        }
        if(cost<best){best=cost;grid=candidate;}
    }
    return grid;
}
vector<float> tile(const Crop& crop,int left,int right){
    int w=right-left;
    vector<float> temp(w*32),out(32*32);
    ocr::resample(56,32,[&](int row,int y,float weight){
        auto* src=crop.v.data()+(14+row)*crop.w+14+left;
        for(int i=0;i<w;++i)temp[y*w+i]+=weight*(255-src[i])/255.f;
    });
    ocr::resample(w,32,[&](int col,int x,float weight){
        for(int y=0;y<32;++y)out[y*32+x]+=weight*temp[y*w+col];
    });
    return out;
}
}
struct CjkGlyphs::Impl {
    vector<Conv> layers={{1,24,1},{24,32,2},{32,48,1},{48,64,2},{64,96,1},{96,96,2}};
    vector<float> bias,projection,invNorm;
    vector<int8_t> centers;
    explicit Impl(const fs::path& path){
        ocr::checkFormat();
        std::ifstream file(path,std::ios::binary);
        char magic[8];
        ocr::readNumbers(file,magic,8);
        if(std::memcmp(magic,"DLCJK001",8))throw Error("Неверный формат модели CJK.");
        for(auto& layer:layers){
            ocr::readWeights(file,layer.bias,layer.out);
            ocr::readWeights(file,layer.weights,layer.in*layer.out*9);
        }
        ocr::readWeights(file,bias,features);
        ocr::readWeights(file,projection,4*4*layers.back().out*features);
        centers.resize(classes*features);
        ocr::readNumbers(file,centers.data(),centers.size());
        ocr::checkEnd(file);
        for(int k=0;k<classes;++k){
            int sum=0;
            for(int i=0;i<features;++i){
                int c=centers[k*features+i];
                sum+=c*c;
            }
            if(!sum)throw Error("Пустой вектор в модели CJK.");
            invNorm.push_back(1/std::sqrt(float(sum)));
        }
    }
    struct Glyph {
        char32_t letter=0;
        float score=0,margin=0;
        bool reliable()const{return score>=.5f&&margin>=.020f;}
        int confidence()const{return min(96,70+int(250*margin));}
    };
    Glyph predict(vector<float> x,bool korean)const{
        vector<float> y;
        int size=32;
        for(auto& layer:layers){
            layer.run(x,size,y);
            size/=layer.stride;
            x.swap(y);
        }
        auto projected=bias;
        for(size_t i=0;i<x.size();++i){
            auto* weights=projection.data()+i*features;
            float a=x[i];
            #pragma omp simd
            for(int j=0;j<features;++j)projected[j]+=weights[j]*a;
        }
        float length=0;
        for(float v:projected)length+=v*v;
        if(!std::isfinite(length)||length<1e-10)return {};
        length=std::sqrt(length);
        for(float& v:projected)v/=length;
        float best=-1,second=-1;
        int index=0,from=korean?hanCount:0,end=korean?classes:hanCount;
        for(int k=from;k<end;++k){
            const auto* center=centers.data()+k*features;
            float dot=0;
            #pragma omp simd reduction(+:dot)
            for(int i=0;i<features;++i)dot+=projected[i]*center[i];
            float score=dot*invNorm[k];
            if(score>best){second=best;best=score;index=k;}
            else if(score>second)second=score;
        }
        return {char32_t((korean?0xac00:0x4e00)+index-from),best,best-second};
    }
    Glyph read(const Crop& crop,int left,int right,bool korean)const{
        auto center=predict(tile(crop,left,right),korean);
        if(center.reliable()||center.score<.45f)return center;
        // A near tie can indicate clipping. Only accept a retry when another
        // origin agrees with the original winner and clears the same threshold.
        for(int shift:{1,-1,2,-2}){
            auto alt=predict(tile(crop,left+shift,right+shift),korean);
            if(alt.letter==center.letter&&alt.reliable())return alt;
        }
        return {};
    }
};
CjkGlyphs::CjkGlyphs(const fs::path& path):impl(std::make_unique<Impl>(path)){}
CjkGlyphs::~CjkGlyphs()=default;
optional<Hit> CjkGlyphs::complete(const Crop& crop,std::u32string text,const vector<float>& centers,
                                     int confidence)const{
    if(text.empty()||text.size()>16||centers.size()!=text.size()||
       crop.h!=84||crop.w<=28||crop.w>2048||crop.v.size()!=size_t(crop.w*crop.h))return {};
    for(int i=0;i<int(text.size());){
        if(!marker(text[i])){++i;continue;}
        int begin=i,end=i+1;
        while(begin>0&&fullWidth(text[begin-1]))--begin;
        while(end<int(text.size())&&fullWidth(text[end]))++end;
        auto grid=locate(crop,centers,begin,end);
        if(grid.pitch<36||grid.pitch>82)return {};
        for(;i<end;++i)if(marker(text[i])){
            auto glyph=impl->read(crop,grid.cut(i-begin),grid.cut(i-begin+1),text[i]==0xe002);
            if(!glyph.reliable())return {};
            text[i]=glyph.letter;
            confidence=min(confidence,glyph.confidence());
        }
    }
    return Hit{clean(utf8(text)),confidence,"nick/cjk"};
}
}

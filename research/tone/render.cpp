#include "VoiceChain.h"
#include "PitchDetector.h"
#include "WavIo.h"
#include <fstream>
#include <filesystem>
using namespace vc;
int main(int,char** argv){
    std::string id=argv[1],method=argv[2],base=id+"."+method;
    auto dry=readWav(id+".wav"),den=readWav(id+"-den.wav");
    auto d=SpectrumAnalyzer::analyze(dry),v=SpectrumAnalyzer::analyze(den);
    auto pitch=PitchDetector::detectFundamental(den);
    if(!pitch.valid)pitch=PitchDetector::detectFundamental(dry);
    double f=pitch.f0Hz;
    auto p=fixedVoiceCleanupParams();
    applyIntensity(p,.10);
    p.autoEqBands=computeNoiseAwareAutoEqBands(v,d,.6,f);
    scaleLowEqCuts(p);
    LoudnessNormalizer meter;
    meter.prepare(48000,0);
    p.inputCalibrationGainDb=computeCalibrationGainDb(meter.measureIntegratedLufs(dry),p);
    std::ofstream out(base+".txt");
    out.precision(10);
    auto measure=[&](const AudioBuffer& x,std::string name){
        float peak=0;
        for(auto& c:x.channels)for(float a:c)peak=std::max(peak,std::abs(a));
        out<<name<<" "<<meter.measureIntegratedLufs(x)<<" "<<20*log10(peak)<<std::endl;
    };
    out<<f<<" "<<pitch.confidence<<" "<<pitch.voicedFrames<<" "<<v.bandDb(150,400)-v.bandDb(500,3500)<<std::endl;
    if(method=="old"){
        measure(dry,id);
        if(std::filesystem::exists(id+"-ref.wav"))measure(readWav(id+"-ref.wav"),id+"-ref");
    }
    float wet=noiseReductionControlToBlend(.75);
    for(int c=0;c<2;c++)for(size_t j=0;j<dry.numFrames();j++)
        den.channels[c][j]=(1-wet)*dry.channels[c][j]+wet*den.channels[c][j];
    for(int t:{0,-100,100,-50,50}){
        auto q=p;
        q.toneAmount=t/100.;
        auto bands=toneAmountBands(q.toneAmount);
    if(method=="new"){
            q.tonePitchHz=tonePitchHz(pitch);
            bands=toneAmountBands(q.toneAmount,q.tonePitchHz);
    }
        if(method=="wide" && t && f>0){
            bands.front().freq=std::clamp(1.7*f,bands.front().freq,450.);
            q.toneAmount=0;
            q.autoEqBands.insert(q.autoEqBands.end(),bands.begin(),bands.end());
        }
        auto stem=base+"."+std::to_string(t);
        std::ofstream graph(stem+".curve");
        Biquad hp;
        hp.setHighpass(48000,q.highpassHz,q.highpassQ);
        graph<<(t?bands.front().freq:0);
        for(int h=1;h<=3;h++)graph<<" "<<(f?eqResponseDb(bands,h*f,48000):0);
        graph<<"\n";
        for(int i=0;i<=240;i++){
            double hz=20*pow(1000.,i/240.);
            graph<<hz<<" "<<eqResponseDb(bands,hz,48000)<<" "<<hp.magnitudeDb(hz,48000)+eqResponseDb(fullEqBands(q),hz,48000)<<"\n";
        }
        for(bool full:{true,false}){
            auto x=full?den:dry;
            if(full){
                VoiceChain chain;
                chain.prepare(48000,2,q);
                chain.process(x);
            }else{
                EqSection eq;
                eq.prepare(2);
                eq.configure(48000,bands);
                eq.process(x);
            }
            auto name=stem+(full?".chain":".eq");
            writeWavFloat32(name+".wav",x);
            measure(x,name);
        }
    }
}

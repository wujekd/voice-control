#include "DenoiseStreamer.h"
#include "WavIo.h"
int main(int,char** argv){
    std::string id=argv[2];
    auto dry=vc::readWav(id+".wav");
    vc::DenoiseStreamer worker;
    worker.start(dry,argv[1]);
    worker.waitUntilComplete();
    if(!worker.modelReady()||!worker.isComplete())return 2;
    vc::writeWavFloat32(id+"-den.wav",worker.denoised());
}

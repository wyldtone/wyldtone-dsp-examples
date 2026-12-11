#include "../wyldtone_fx_common/DriveV02.h"
using namespace wyldfx;
namespace {
drive02::Processor<true> processor;
constexpr ParameterSpec P[]={
    {"gain","Gain","%",0,100,65,1},{"tight","Tight","%",0,100,60,1},
    {"tone","Tone","%",0,100,48,1},{"body","Body","%",0,100,50,1},
    {"level","Level","dB",-30,12,-6,0.5f},{"mix","Mix","%",0,100,100,1},
    {"oversampling","Oversampling","",0,2,2,1,drive02::kOversamplingChoices,3}
};
}
extern "C" const char* wyldfx_name(){return "Modern Amp Distortion";}
extern "C" const ParameterSpec* wyldfx_parameters(){return P;}
extern "C" int32_t wyldfx_parameter_count(){return 7;}
extern "C" void wyldfx_prepare(int32_t rate,int32_t,int32_t){processor.prepare(rate);}
extern "C" void wyldfx_process(const float* in,float* out,int32_t frames,int32_t chans){
    processor.process(in,out,frames,chans);
}

// Constant latency in all three modes keeps dry/wet and parallel paths aligned.
#ifdef __EMSCRIPTEN__
#include "wasm_plugin.h"
#define WYLDFX_LATENCY_EXPORT WASM_PLUGIN_EXPORT
#else
#define WYLDFX_LATENCY_EXPORT
#endif
extern "C" WYLDFX_LATENCY_EXPORT int32_t plugin_latency_samples(void) { return drive02::kLatency; }
extern "C" WYLDFX_LATENCY_EXPORT int32_t plugin_max_latency_samples(void) { return drive02::kLatency; }

// Embedded extraction on iPhone and iPad. Called only on the conversion worker.
#include <Python/Python.h>
#import <Foundation/Foundation.h>
#include <JuceHeader.h>
#include <lame.h>
#include <mutex>

namespace DAW::LinkAudio {
static bool startPython() {
    static std::once_flag once;
    static bool ready=false;
    std::call_once(once,[] {
        NSString* root=NSBundle.mainBundle.resourcePath;
        NSString* home=[root stringByAppendingPathComponent:@"python"];
        NSString* packages=[root stringByAppendingPathComponent:@"LinkPackages"];
        setenv("PYTHONHOME",home.fileSystemRepresentation,1);
        setenv("PYTHONPATH",packages.fileSystemRepresentation,1);
        setenv("SSL_CERT_FILE",[[packages stringByAppendingPathComponent:@"certifi/cacert.pem"] fileSystemRepresentation],1);
        PyConfig config;
        PyConfig_InitPythonConfig(&config);
        config.install_signal_handlers=0;
        config.write_bytecode=0;
        config.parse_argv=0;
        auto status=Py_InitializeFromConfig(&config);
        PyConfig_Clear(&config);
        if (!PyStatus_Exception(status)) {ready=true;PyEval_SaveThread();}
    });
    return ready;
}
static bool extract(const juce::String& url,const juce::File& folder) {
    if (!startPython()) return false;
    auto lock=PyGILState_Ensure();
    auto* module=PyImport_ImportModule("apex_link_audio");
    auto* result=module?PyObject_CallMethod(module,"download","ss",url.toRawUTF8(),folder.getFullPathName().toRawUTF8()):nullptr;
    const bool ok=result!=nullptr;
    if (!ok) PyErr_Clear();
    Py_XDECREF(result);Py_XDECREF(module);
    PyGILState_Release(lock);
    return ok;
}
juce::String convertOnAppleMobile(const juce::String& url,const juce::File& folder) {
    @autoreleasepool {
        if (!extract(url,folder)) return "Could not read the media link on this device.";
        const auto files=folder.findChildFiles(juce::File::findFiles,false,"source.*");
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader;
        for (const auto& file:files) {
            reader.reset(formats.createReaderFor(file));
            if (reader) break;
        }
        if (!reader || reader->lengthInSamples<=0 || reader->numChannels==0) return "The downloaded audio format could not be decoded.";
        auto mp3=std::unique_ptr<lame_global_flags,decltype(&lame_close)>(lame_init(),lame_close);
        auto output=folder.getChildFile("APEX Audio.mp3").createOutputStream();
        if (!mp3 || !output || !output->openedOk()) return "Could not create the MP3.";
        lame_set_in_samplerate(mp3.get(),int(reader->sampleRate));
        lame_set_num_channels(mp3.get(),reader->numChannels>1?2:1);
        lame_set_VBR(mp3.get(),vbr_default);
        lame_set_VBR_quality(mp3.get(),2);
        if (lame_init_params(mp3.get())<0) return "Unsupported source sample rate.";
        juce::AudioBuffer<float> pcm(2,8192);
        std::array<unsigned char,18000> bytes;
        for (juce::int64 pos=0;pos<reader->lengthInSamples;pos+=pcm.getNumSamples()) {
            int frames=int(juce::jmin<juce::int64>(pcm.getNumSamples(),reader->lengthInSamples-pos));
            if (!reader->read(&pcm,0,frames,pos,true,true)) return "Could not read the downloaded audio.";
            int size=lame_encode_buffer_ieee_float(mp3.get(),pcm.getReadPointer(0),pcm.getReadPointer(1),frames,bytes.data(),int(bytes.size()));
            if (size<0 || !output->write(bytes.data(),size)) return "Could not write the MP3.";
        }
        const int remaining=lame_encode_flush(mp3.get(),bytes.data(),int(bytes.size()));
        if (remaining<0 || !output->write(bytes.data(),remaining)) return "Could not finish the MP3.";
        output->flush();return output->getStatus().getErrorMessage();
    }
}
}

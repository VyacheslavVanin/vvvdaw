#pragma once
#include "PluginInstance.h"
#include "core/Constants.h"
#include <memory>
#include <mutex>
#include <vector>
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
#include <pluginterfaces/vst/ivstevents.h>
#include <pluginterfaces/gui/iplugview.h>
#include "MemoryStream.h"
#include <public.sdk/source/vst/hosting/hostclasses.h>

class VST3Instance;

class HostComponentHandler : public Steinberg::Vst::IComponentHandler {
public:
    void setController(Steinberg::Vst::IEditController* ctrl) { m_controller = ctrl; }
    void setInstance(VST3Instance* inst) { m_instance = inst; }

    Steinberg::tresult PLUGIN_API beginEdit(Steinberg::Vst::ParamID) override { return Steinberg::kResultTrue; }
    Steinberg::tresult PLUGIN_API performEdit(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue value) override;
    Steinberg::tresult PLUGIN_API endEdit(Steinberg::Vst::ParamID) override { return Steinberg::kResultTrue; }
    Steinberg::tresult PLUGIN_API restartComponent(Steinberg::int32) override { return Steinberg::kResultTrue; }

    DECLARE_FUNKNOWN_METHODS

private:
    Steinberg::Vst::IEditController* m_controller = nullptr;
    VST3Instance* m_instance = nullptr;
};

class HostParamValueQueue : public Steinberg::Vst::IParamValueQueue {
public:
    HostParamValueQueue() = default;

    Steinberg::Vst::ParamID PLUGIN_API getParameterId() override { return m_paramId; }
    Steinberg::int32 PLUGIN_API getPointCount() override { return static_cast<Steinberg::int32>(m_points.size()); }

    Steinberg::tresult PLUGIN_API getPoint(Steinberg::int32 index, Steinberg::int32& sampleOffset,
                                Steinberg::Vst::ParamValue& value) override {
        if (index < 0 || index >= static_cast<Steinberg::int32>(m_points.size()))
            return Steinberg::kInvalidArgument;
        sampleOffset = m_points[index].first;
        value = m_points[index].second;
        return Steinberg::kResultTrue;
    }

    Steinberg::tresult PLUGIN_API addPoint(Steinberg::int32 sampleOffset, Steinberg::Vst::ParamValue value,
                                Steinberg::int32& index) override {
        index = static_cast<Steinberg::int32>(m_points.size());
        m_points.emplace_back(sampleOffset, value);
        return Steinberg::kResultTrue;
    }

    void setParameterId(Steinberg::Vst::ParamID id) { m_paramId = id; }
    void clear() { m_points.clear(); }

    DECLARE_FUNKNOWN_METHODS

private:
    Steinberg::Vst::ParamID m_paramId = 0;
    std::vector<std::pair<Steinberg::int32, Steinberg::Vst::ParamValue>> m_points;
};

class HostParameterChanges : public Steinberg::Vst::IParameterChanges {
public:
    HostParameterChanges() = default;

    Steinberg::int32 PLUGIN_API getParameterCount() override {
        return static_cast<Steinberg::int32>(m_queues.size());
    }

    Steinberg::Vst::IParamValueQueue* PLUGIN_API getParameterData(Steinberg::int32 index) override {
        if (index < 0 || index >= static_cast<Steinberg::int32>(m_queues.size()))
            return nullptr;
        return &m_queues[index];
    }

    Steinberg::Vst::IParamValueQueue* PLUGIN_API addParameterData(const Steinberg::Vst::ParamID& id,
                                                                   Steinberg::int32& index) override {
        for (Steinberg::int32 i = 0; i < static_cast<Steinberg::int32>(m_queues.size()); ++i) {
            if (m_queues[i].getParameterId() == id) {
                index = i;
                return &m_queues[i];
            }
        }
        index = static_cast<Steinberg::int32>(m_queues.size());
        m_queues.emplace_back();
        m_queues.back().setParameterId(id);
        return &m_queues.back();
    }

    void clear() {
        for (auto& q : m_queues)
            q.clear();
    }

    DECLARE_FUNKNOWN_METHODS

private:
    std::vector<HostParamValueQueue> m_queues;
};

class HostEventList : public Steinberg::Vst::IEventList {
public:
    HostEventList() = default;

    Steinberg::int32 PLUGIN_API getEventCount() override {
        return static_cast<Steinberg::int32>(m_events.size());
    }

    Steinberg::tresult PLUGIN_API getEvent(Steinberg::int32 index, Steinberg::Vst::Event& e) override {
        if (index < 0 || index >= static_cast<Steinberg::int32>(m_events.size()))
            return Steinberg::kInvalidArgument;
        e = m_events[index];
        return Steinberg::kResultTrue;
    }

    Steinberg::tresult PLUGIN_API addEvent(Steinberg::Vst::Event& e) override {
        m_events.push_back(e);
        return Steinberg::kResultTrue;
    }

    void setFromMidi(const MidiBuffer* midi) {
        m_events.clear();
        if (!midi) return;
        for (const auto& m : *midi) {
            uint8_t status = m.status;
            Steinberg::Vst::Event e{};
            e.busIndex = 0;
            e.sampleOffset = m.sampleOffset;
            if ((status & 0xF0) == 0x90 && m.data2 > 0) {
                e.type = Steinberg::Vst::Event::kNoteOnEvent;
                e.noteOn.noteId = -1;
                e.noteOn.pitch = m.data1;
                // VST3 velocities are normalised to 0..1; MidiBuffer stores 0..127.
                e.noteOn.velocity = m.data2 / 127.0f;
            } else if ((status & 0xF0) == 0x80 || ((status & 0xF0) == 0x90 && m.data2 == 0)) {
                e.type = Steinberg::Vst::Event::kNoteOffEvent;
                e.noteOff.noteId = -1;
                e.noteOff.pitch = m.data1;
                e.noteOff.velocity = m.data2 / 127.0f;
            } else {
                continue;
            }
            m_events.push_back(e);
        }
    }

    DECLARE_FUNKNOWN_METHODS

private:
    std::vector<Steinberg::Vst::Event> m_events;
};

class VST3Instance : public PluginInstance {
public:
    VST3Instance();
    ~VST3Instance() override;

    bool load(const QString& path) override;
    bool activate(double sampleRate, int maxBlockSize) override;
    bool deactivate() override;

    // Activates a VST3 component/processor. setupProcessing() must run before
    // activateBus(): JUCE's VST3 wrapper builds its host-bus map inside
    // setupProcessing(), so an earlier activateBus() is dropped and the plugin
    // then receives silence (see VST3Instance.cpp).
    static bool activateComponent(Steinberg::Vst::IComponent* component,
                                  Steinberg::Vst::IAudioProcessor* processor,
                                  Steinberg::Vst::ProcessSetup& setup);

    // Host/plugin channel-count adaptation for the input buses. Split out as a
    // static so it can be tested directly: the caller owns every buffer, and
    // monoFoldPtrs in particular must outlive the plugin's process() call (a
    // local array here used to dangle once the frame was reused, which made
    // ZamEQ2 fault reading inputs[0]).
    struct InputBusLayout {
        const std::vector<Steinberg::int32>* busChannels = nullptr;
        const std::vector<bool>* busIsSidechain = nullptr;
        const std::vector<int>* busSidechainOffset = nullptr;
        std::vector<float*>* sidechainPtrs = nullptr;
        int sidechainChannelCount = 0;
        // Persistent storage for the folded-mono channel-pointer arrays. Must
        // hold at least numInBuses entries and must outlive process().
        std::vector<float*>* monoFoldPtrs = nullptr;
        std::vector<float*>* expandPtrs = nullptr;
        std::vector<float>* monoScratch = nullptr;
    };
    static void buildInputBuses(const InputBusLayout& layout,
                                Steinberg::Vst::AudioBusBuffers* inBuses, int numInBuses,
                                float** inputBuffers, int numSamples, int numChannels);

    bool process(float** inputBuffers, float** outputBuffers,
                 int numSamples, int numChannels,
                 const MidiBuffer* midi = nullptr) override;
    bool isInstrument() const override { return m_isInstrument; }
    int audioOutputChannels() const override;
    std::vector<QString> audioOutputNames() const override;

    int sidechainChannelCount() const override { return m_sidechainChannelCount; }
    float* sidechainBuffer(int channel) override;
    void clearSidechainBuffers() override;
    QString sidechainInputName() const override { return "Sidechain"; }

    QString name() const override;
    QString vendor() const override;
    QString pluginId() const override;
    QString filePath() const override;

    bool isActive() const override;
    void setEnabled(bool enabled) override;
    bool isEnabled() const override;

    int latencySamples() const override;
    std::vector<PluginPortInfo> ports() const override;

    void setParameter(int index, float value) override;
    float getParameter(int index) const override;

    bool hasEditor() const override;
    void* createEditor(void* parentWindow) override;
    void destroyEditor() override;
    void resizeEditor(int width, int height) override;
    bool getEditorSize(int& width, int& height) const override;

    QJsonObject stateToJson() const override;
    void stateFromJson(const QJsonObject& json) override;

    void queueInputParamChange(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue value);
    void handlePerformEdit(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue value);

private:
    bool m_enabled = true;
    bool m_active = false;
    bool m_isInstrument = false;
    double m_sampleRate = vvvdaw::DefaultSampleRate;
    int m_maxBlockSize = vvvdaw::DefaultBufferSize;
    QString m_filePath;
    QString m_name;
    QString m_vendor;
    QString m_pluginId;

    void* m_dlHandle = nullptr;
    Steinberg::IPtr<Steinberg::Vst::IComponent> m_component;
    Steinberg::IPtr<Steinberg::Vst::IAudioProcessor> m_audioProcessor;
    Steinberg::IPtr<Steinberg::Vst::IEditController> m_controller;
    Steinberg::IPtr<Steinberg::Vst::IConnectionPoint> m_componentCP;
    Steinberg::IPtr<Steinberg::Vst::IConnectionPoint> m_controllerCP;

    Steinberg::Vst::HostApplication m_hostApp;
    bool m_separateController = false;
    Steinberg::IPlugView* m_editorView = nullptr;
    Steinberg::IPlugFrame* m_frame = nullptr;
    void* m_frameImpl = nullptr;
    bool m_editorCrashed = false;

    HostComponentHandler m_componentHandler;
    HostParameterChanges m_outputParamChanges;
    HostParameterChanges m_inputParamChanges;
    HostEventList m_eventList;
    std::mutex m_paramMutex;

    std::vector<Steinberg::int32> m_inputBusChannels;
    std::vector<Steinberg::int32> m_outputBusChannels;
    std::vector<QString> m_outputBusNames;
    std::vector<float> m_monoScratch;
    // Persistent per-bus storage for the mono-fold channel pointer arrays.
    // Sized to the input bus count in load(); see buildInputBuses().
    std::vector<float*> m_monoFoldInPtrs;

    // Channel-count adaptation between the host and the plugin buses. A mono
    // host track feeding a stereo plugin must be expanded to the bus width
    // (JUCE rejects a narrower layout and processes a blank buffer), and a
    // plugin with more output channels than the host must be folded back down.
    std::vector<std::vector<float>> m_expandInScratch;
    std::vector<float*> m_expandInPtrs;
    std::vector<std::vector<float>> m_reduceOutScratch;
    std::vector<float*> m_reduceOutPtrs;
    void refreshScratchPtrs();

    // Fills the VST3 input/output bus descriptors for one process() call,
    // adapting between the host's channel count and each bus width.
    void configureInputBuses(Steinberg::Vst::AudioBusBuffers* inBuses, int numInBuses,
                             float** inputBuffers, int numSamples, int numChannels);
    bool configureOutputBuses(Steinberg::Vst::AudioBusBuffers* outBuses, int numOutBuses,
                              float** outputBuffers, int numChannels, int pluginOutChannels);

    // Sidechain (kAux) input buses: which input buses are sidechain, the first
    // sidechain channel for each (or -1), the total sidechain channel count and
    // the scratch buffers the host accumulates the key signal into.
    std::vector<bool> m_inputBusIsSidechain;
    std::vector<int> m_inputBusSidechainOffset;
    int m_sidechainChannelCount = 0;
    std::vector<std::vector<float>> m_sidechainBuffers;
    std::vector<float*> m_sidechainChannelPtrs;
};

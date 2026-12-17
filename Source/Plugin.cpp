#include <juce_audio_utils/juce_audio_utils.h>
#include "Analyzer.h"

static juce::String u (const char* s) { return juce::String::fromUTF8 (s); }

class ClaveTempo : public juce::AudioProcessor, private juce::Timer
{
public:
    Analyzer analyzer;
    bool listening = true;
    juce::String status;

    ClaveTempo() : AudioProcessor (BusesProperties()
        .withInput ("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    {
        formats.registerBasicFormats();
        startTimerHz (30);
    }
    ~ClaveTempo() override { stopTimer(); }

    void prepareToPlay (double rate, int) override { hostRate = rate; }
    void releaseResources() override {}

    // el audio pasa sin cambios; solo se copia en mono para analizarlo
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        const int channels = getTotalNumInputChannels();
        if (channels == 0) return;
        auto write = fifo.write (juce::jmin (buffer.getNumSamples(), fifo.getFreeSpace()));
        int source = 0;
        write.forEach ([&] (int index)
        {
            float sum = 0;
            for (int ch = 0; ch < channels; ++ch) sum += buffer.getSample (ch, source);
            ring[(size_t) index] = sum / (float) channels;
            ++source;
        });
    }

    void listen()
    {
        reader.reset();
        listening = true;
        analyzer.reset (hostRate);
        status = "Escuchando: dale play en tu DAW";
    }

    void openFile (const juce::File& file)
    {
        reader.reset (formats.createReaderFor (file));
        if (reader == nullptr) { status = "No pude abrir ese archivo"; return; }
        listening = false;
        position = 0;
        analyzer.reset (reader->sampleRate);
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Clave Tempo"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

private:
    void timerCallback() override
    {
        if (listening && analyzer.sr != hostRate.load()) analyzer.reset (hostRate);
        {
            auto read = fifo.read (fifo.getNumReady());
            if (listening)
            {
                analyzer.push (ring.data() + read.startIndex1, (size_t) read.blockSize1);
                analyzer.push (ring.data() + read.startIndex2, (size_t) read.blockSize2);
            }
        }
        if (reader == nullptr) return;

        const int n = (int) juce::jmin ((juce::int64) (reader->sampleRate * 2), reader->lengthInSamples - position);
        if (n <= 0) { reader.reset(); status = u ("Análisis del archivo terminado"); return; }
        juce::AudioBuffer<float> chunk ((int) reader->numChannels, n);
        reader->read (&chunk, 0, n, position, true, true);
        for (int ch = 1; ch < chunk.getNumChannels(); ++ch) chunk.addFrom (0, 0, chunk, ch, 0, n);
        chunk.applyGain (1.0f / (float) chunk.getNumChannels());
        analyzer.push (chunk.getReadPointer (0), (size_t) n);
        position += n;
        status = "Analizando " + juce::String ((int) (100 * position / reader->lengthInSamples)) + " %";
    }

    std::atomic<double> hostRate { 44100 };
    juce::AbstractFifo fifo { 1 << 18 };
    std::vector<float> ring = std::vector<float> (1 << 18);
    juce::AudioFormatManager formats;
    std::unique_ptr<juce::AudioFormatReader> reader;
    juce::int64 position = 0;
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor (ClaveTempo& p) : AudioProcessorEditor (p), plugin (p)
    {
        for (auto* b : { &live, &open, &clear, &half, &twice }) addAndMakeVisible (b);
        live.onClick  = [this] { factor = 1; plugin.listen(); };
        clear.onClick = [this] { factor = 1; plugin.listen(); };
        half.onClick  = [this] { factor *= 0.5f; };
        twice.onClick = [this] { factor *= 2.0f; };
        open.onClick  = [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Elige un audio", juce::File(), "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this] (const juce::FileChooser& c)
                {
                    if (c.getResult().existsAsFile()) { factor = 1; plugin.openFile (c.getResult()); }
                });
        };

        sensitivity.setRange (0, 100, 1);
        sensitivity.setValue (50, juce::dontSendNotification);
        sensitivity.onValueChange = [this]
        { plugin.analyzer.gate = (float) std::pow (10.0, -1.3 - sensitivity.getValue() * 0.02); };
        addAndMakeVisible (sensitivity);

        range.addItemList ({ "BPM 70-180", "BPM 60-120 (lento)", "BPM 110-200 (rapido)" }, 1);
        range.setSelectedId (plugin.analyzer.minBpm == 60 ? 2 : plugin.analyzer.minBpm == 110 ? 3 : 1, juce::dontSendNotification);
        range.onChange = [this]
        {
            const int i = range.getSelectedItemIndex();
            plugin.analyzer.minBpm = i == 1 ? 60.0f : i == 2 ? 110.0f : 70.0f;
            plugin.analyzer.maxBpm = i == 1 ? 120.0f : i == 2 ? 200.0f : 180.0f;
        };
        addAndMakeVisible (range);

        setSize (520, 340);
        startTimerHz (4);
    }

    void paint (juce::Graphics& g) override
    {
        static const char* names[] = { "Do","Do#","Re","Mib","Mi","Fa","Fa#","Sol","Lab","La","Sib","Si" };
        static const char* letters[] = { "C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B" };
        g.fillAll (juce::Colour (0xff17131f));
        g.setColour (juce::Colour (0xffffb347));
        g.setFont (24.0f);
        g.drawText ("CLAVE / TEMPO", 0, 10, getWidth(), 30, juce::Justification::centred);

        float confidence = 0;
        const int k = plugin.analyzer.key (confidence);
        juce::String title = "--", detail = "Esperando audio";
        if (k >= 0)
        {
            const bool minorKey = k >= 12;
            const int pc = k % 12, relative = (pc + (minorKey ? 3 : 9)) % 12;
            const int camelot = ((minorKey ? pc + 3 : pc) * 7 + 7) % 12 + 1;
            title = juce::String (names[pc]) + (minorKey ? " menor" : " mayor");
            detail = juce::String (letters[pc]) + (minorKey ? "m" : "") + "  |  Camelot " + juce::String (camelot)
                   + (minorKey ? "A" : "B") + "  |  Relativa: " + names[relative] + (minorKey ? " mayor" : " menor")
                   + "  |  Seguridad " + juce::String ((int) (confidence * 100)) + " %";
        }
        const float tempo = plugin.analyzer.bpm() * factor;

        g.setColour (juce::Colours::white);
        g.setFont (40.0f);
        g.drawText (title, 10, 55, 300, 60, juce::Justification::centred);
        g.drawText (tempo > 0 ? juce::String (tempo, 1) : juce::String ("--"), 320, 55, 190, 50, juce::Justification::centred);
        g.setFont (14.0f);
        g.drawText ("BPM", 320, 100, 190, 20, juce::Justification::centred);
        g.drawText (detail, 10, 130, 500, 20, juce::Justification::centred);
        g.drawText (plugin.status, 10, 310, 500, 20, juce::Justification::centred);
        g.drawText ("Sensibilidad", 20, 255, 100, 25, juce::Justification::left);

        double peak = 1e-9;
        for (double c : plugin.analyzer.chroma) peak = std::max (peak, c);
        for (int i = 0; i < 12; ++i)
        {
            const float h = (float) (50 * plugin.analyzer.chroma[i] / peak);
            g.setColour (juce::Colour (0xffffb347));
            g.fillRect (25.0f + 40.0f * (float) i, 210.0f - h, 30.0f, h);
            g.setColour (juce::Colours::grey);
            g.drawText (letters[i], 20 + 40 * i, 213, 40, 18, juce::Justification::centred);
        }
    }

    void resized() override
    {
        live.setBounds (20, 275, 90, 28);
        open.setBounds (115, 275, 120, 28);
        clear.setBounds (240, 275, 80, 28);
        half.setBounds (325, 275, 80, 28);
        twice.setBounds (410, 275, 90, 28);
        sensitivity.setBounds (115, 255, 200, 18);
        range.setBounds (325, 240, 175, 28);
        sensitivity.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    }

private:
    void timerCallback() override { repaint(); }

    ClaveTempo& plugin;
    float factor = 1;
    juce::TextButton live { "Escuchar" }, open { "Abrir archivo" }, clear { "Reiniciar" },
                     half { "BPM / 2" }, twice { "BPM x 2" };
    juce::Slider sensitivity;
    juce::ComboBox range;
    std::unique_ptr<juce::FileChooser> chooser;
};

juce::AudioProcessorEditor* ClaveTempo::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ClaveTempo(); }

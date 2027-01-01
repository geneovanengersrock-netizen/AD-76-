#include <juce_audio_utils/juce_audio_utils.h>
#include "BinaryData.h"
using namespace juce;
static const Colour red (0xffd9202b), grey (0xffc9c9cc), panel (0xff0b0b0d);
using APVTS = AudioProcessorValueTreeState;

static APVTS::ParameterLayout layout()
{
    APVTS::ParameterLayout l;
    auto add = [&] (const char* id, const char* name, float lo, float hi, float def) {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi, 0.1f), def)); };
    add ("input", "Input", 0, 48, 24);   add ("output", "Output", -24, 24, 0);
    add ("attack", "Attack", 1, 7, 3);   add ("release", "Release", 1, 7, 5);
    add ("trim", "Trim", -12, 12, 0);
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "ratio", 1 }, "Ratio", StringArray { "4", "8", "12", "20", "All" }, 0));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    return l;
}

struct Proc : AudioProcessor
{
    APVTS state { *this, nullptr, "AD76", layout() };
    std::atomic<float> grDb { 0.0f }, outDb { -90.0f };
    float env = 0; double sr = 44100;

    Proc() : AudioProcessor (BusesProperties().withInput ("In", AudioChannelSet::stereo()).withOutput ("Out", AudioChannelSet::stereo())) {}
    float get (const char* id) const { return state.getRawParameterValue (id)->load(); }
    void prepareToPlay (double rate, int) override { sr = rate; env = 0; }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& b) const override
    {
        auto o = b.getMainOutputChannelSet();
        return o == b.getMainInputChannelSet() && (o == AudioChannelSet::mono() || o == AudioChannelSet::stereo());
    }
    void processBlock (AudioBuffer<float>& buf, MidiBuffer&) override
    {
        ScopedNoDenormals nd;
        const int ch = buf.getNumChannels(), len = buf.getNumSamples(), ri = (int) get ("ratio");
        const bool bypass = get ("bypass") > 0.5f, all = ri == 4;
        const float ratios[] { 4, 8, 12, 20, 20 }, thresholds[] { -24, -22, -21, -20, -27 };
        const double att = 0.0008 * std::pow (0.025, (get ("attack") - 1) / 6.0);
        const double rel = 1.1 * std::pow (0.05 / 1.1, (get ("release") - 1) / 6.0);
        const float a = (float) std::exp (-1.0 / (att * sr)), r = (float) std::exp (-1.0 / (rel * sr));
        const float slope = 1.0f - 1.0f / ratios[ri], thr = thresholds[ri], drive = all ? 3.0f : 1.2f;
        const float gi = Decibels::decibelsToGain (get ("input"));
        const float go = Decibels::decibelsToGain (get ("output") + get ("trim"));
        double sum = 0;
        for (int n = 0; n < len; ++n)
        {
            if (bypass) env = 0;
            else
            {
                float peak = 0;
                for (int c = 0; c < ch; ++c) peak = jmax (peak, std::abs (buf.getSample (c, n)));
                const float t = jmax (0.0f, Decibels::gainToDecibels (peak * gi, -180.0f) - thr) * slope;
                env = t + (t > env ? a : r) * (env - t);
                const float g = gi * Decibels::decibelsToGain (-env);
                for (int c = 0; c < ch; ++c)
                    buf.setSample (c, n, std::tanh (buf.getSample (c, n) * g * drive) / drive * go);
            }
            if (ch > 0) sum += square (buf.getSample (0, n));
        }
        grDb = env;
        outDb = (float) (10.0 * std::log10 (sum / jmax (1, len) + 1e-9));
    }
    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "AD-76"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
    void getStateInformation (MemoryBlock& m) override { if (auto x = state.copyState().createXml()) copyXmlToBinary (*x, m); }
    void setStateInformation (const void* d, int s) override
    { if (auto x = getXmlFromBinary (d, s)) state.replaceState (ValueTree::fromXml (*x)); }
};

struct Look : LookAndFeel_V4
{
    void drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float from, float to, Slider& s) override
    {
        const bool screw = s.getName() == "trim";
        auto k = Rectangle<int> (x, y, w, h).toFloat().reduced (5.0f);
        const auto c = k.getCentre();
        const float d = k.getWidth(), ang = from + pos * (to - from);
        g.setColour (Colours::black); g.fillEllipse (k.expanded (3).translated (0, 4));
        auto metal = [&] (Rectangle<float> r) {
            for (int i = 0; i < 180; ++i) {
                const float a = i * MathConstants<float>::twoPi / 180.0f;
                Path p; p.addPieSegment (r, a, a + 0.045f, 0.0f);
                g.setColour (Colour::greyLevel (0.6f + 0.35f * std::cos (a * 4.0f))); g.fillPath (p);
            } };
        metal (k);
        if (! screw) {
            g.setColour (Colour (0xff151517)); g.fillEllipse (k.reduced (d * 0.18f));
            metal (k.reduced (d * 0.23f));
        }
        Path p;
        if (screw) p.addRectangle (-d * 0.3f, -2.0f, d * 0.6f, 4.0f);
        else       p.addRectangle (-2.0f, -d * 0.46f, 4.0f, d * 0.2f);
        g.setColour (Colour (0xff111111)); g.fillPath (p, AffineTransform::rotation (ang).translated (c.x, c.y));
    }
};

struct Square : Button
{
    Square() : Button ({}) {}
    void paintButton (Graphics& g, bool, bool down) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (Colours::black); g.fillRect (r);
        const bool on = getToggleState();
        g.setColour (Colour (on || down ? 0xff08080a : 0xff2c2c30)); g.fillRect (r.reduced (2));
        g.setColour (on ? red.brighter (0.2f) : Colour (0xff77777a));
        g.fillRect (on ? r.reduced (3).withSizeKeepingCentre (r.getWidth() - 6, 5) : r.reduced (2).removeFromTop (1));
    }
};

struct Power : Button
{
    Power() : Button ("Bypass") { setClickingTogglesState (true); }
    void paintButton (Graphics& g, bool, bool) override
    {
        g.fillAll (Colours::black);
        g.setColour (getToggleState() ? Colour (0xff4a1215) : Colour (0xffff2b35));
        g.fillRect (getLocalBounds().reduced (4));
    }
};

struct Editor : AudioProcessorEditor, private Timer
{
    Proc& proc; Look look;
    Slider knobs[5];
    std::unique_ptr<APVTS::SliderAttachment> links[5];
    Square ratio[5], mode[4];
    Power bypass;
    std::unique_ptr<APVTS::ButtonAttachment> bypassLink;
    std::unique_ptr<ParameterAttachment> ratioLink;
    Image bg = ImageCache::getFromMemory (BinaryData::bg_png, BinaryData::bg_pngSize);
    float needle = -20; int meterMode = 0;
    const Rectangle<int> meter { 672, 46, 236, 142 };

    Editor (Proc& p) : AudioProcessorEditor (p), proc (p)
    {
        const char* ids[] { "input", "output", "trim", "attack", "release" };
        const int cx[] { 190, 374, 282, 505, 505 }, cy[] { 130, 130, 214, 78, 188 }, size[] { 112, 112, 28, 50, 50 };
        for (int i = 0; i < 5; ++i)
        {
            auto& k = knobs[i];
            k.setName (ids[i]);
            k.setLookAndFeel (&look);
            k.setSliderStyle (Slider::RotaryVerticalDrag);
            k.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
            k.setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
            k.setPopupDisplayEnabled (true, false, this);
            addAndMakeVisible (k);
            links[i] = std::make_unique<APVTS::SliderAttachment> (p.state, ids[i], k);
            auto* param = p.state.getParameter (ids[i]);
            k.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
            k.setBounds (Rectangle<int> (size[i] + 10, size[i] + 10).withCentre ({ cx[i], cy[i] }));
        }
        static constexpr int choice[] { 3, 2, 1, 0, 4 };   // buttons read 20, 12, 8, 4, All
        ratioLink = std::make_unique<ParameterAttachment> (*p.state.getParameter ("ratio"), [this] (float v) {
            for (int i = 0; i < 5; ++i) ratio[i].setToggleState (choice[i] == roundToInt (v), dontSendNotification); });
        for (int i = 0; i < 5; ++i)
        {
            ratio[i].onClick = [this, i] { ratioLink->setValueAsCompleteGesture ((float) choice[i]); };
            addAndMakeVisible (ratio[i]);
            ratio[i].setBounds (604, 46 + i * 32, 24, 31);
        }
        for (int i = 0; i < 4; ++i)
        {
            addAndMakeVisible (mode[i]);
            mode[i].setBounds (934, 46 + i * 36, 24, 35);
            mode[i].onClick = [this, i] { meterMode = i; for (int j = 0; j < 4; ++j) mode[j].setToggleState (i == j, dontSendNotification); };
        }
        mode[0].setToggleState (true, dontSendNotification);
        addAndMakeVisible (bypass);
        bypass.setBounds (38, 112, 28, 40);
        bypassLink = std::make_unique<APVTS::ButtonAttachment> (p.state, "bypass", bypass);
        ratioLink->sendInitialUpdate();
        setSize (1100, 280);
        startTimerHz (30);
    }
    ~Editor() override { for (auto& k : knobs) k.setLookAndFeel (nullptr); }
    void timerCallback() override
    {
        const float level = proc.outDb.load();
        const float v = meterMode == 0 ? -proc.grDb.load() : meterMode == 1 ? level + 14.0f : meterMode == 2 ? level + 18.0f : -20.0f;
        needle += (jlimit (-20.0f, 3.0f, v) - needle) * 0.3f;
        repaint (meter);
    }
    void paint (Graphics& g) override
    {
        g.drawImage (bg, getLocalBounds().toFloat());
        drawMeter (g);
    }
    void drawMeter (Graphics& g)
    {
        Graphics::ScopedSaveState save (g);
        auto m = meter.toFloat();
        g.reduceClipRegion (meter);
        g.setGradientFill (ColourGradient (Colour (0xffffffff), m.getCentreX(), m.getBottom(), Colour (0xffc4c1b9), m.getX(), m.getY(), true));
        g.fillRect (m);
        const Point<float> pivot (m.getCentreX(), m.getBottom() + 14);
        auto pt = [&] (float db, float rad) {
            const float ang = degreesToRadians (-48.0f + 96.0f * (std::pow (10.0f, db / 20.0f) - 0.1f) / 1.3125f);
            return pivot.translated (rad * std::sin (ang), -rad * std::cos (ang)); };
        g.setFont (12.0f);
        for (int v : { -20, -10, -7, -5, -3, -2, -1, 0, 1, 2, 3 })
        {
            g.setColour (v > 0 ? red : Colour (0xff17120a));
            g.drawLine (Line<float> (pt ((float) v, 110), pt ((float) v, 122)), 2.0f);
            g.drawText (String (std::abs (v)), Rectangle<float> (22, 14).withCentre (pt ((float) v, 132)), Justification::centred);
        }
        g.setColour (Colour (0xff17120a)); g.setFont (Font (FontOptions (28.0f, Font::bold)));
        g.drawText ("VU", meter.withTrimmedTop (64).withHeight (32), Justification::centred);
        g.drawLine (Line<float> (pivot, pt (needle, 126)), 2.0f);
        g.fillEllipse (Rectangle<float> (56, 56).withCentre (pivot));
        g.setColour (Colours::black); g.drawRect (meter, 9);
    }
};
AudioProcessorEditor* Proc::createEditor() { return new Editor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Proc(); }

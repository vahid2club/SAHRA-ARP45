// One-shot / twice / looping samples: intro, 4 fills, ending, 4 FX pads
struct SampleBank
{
    static constexpr int SLOTS = 10, FIRST_PAD = 6;
    enum { ONCE, TWICE, LOOP };
    struct Slot
    {
        AudioBuffer<float> audio; double rate = 44100; String path;
        std::atomic<int> mode { ONCE }, volume { 80 }, command { 0 };   // command: 1 start, 2 stop
        std::atomic<bool> playing { false };
        double pos = 0; int left = 0; float fade = 1.0f; bool stopping = false;   // audio thread
    };
    Slot slot[SLOTS + 1];   // the last one is the file-browser preview
    SpinLock lock;
    static String name(int i) { const char* n[] = { "INTRO", "FILL 1", "FILL 2", "FILL 3", "FILL 4", "ENDING", "PAD 1", "PAD 2", "PAD 3", "PAD 4" }; return n[i]; }

    bool load(int i, const File& f)
    {
        AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r(fm.createReaderFor(f));
        if (r == nullptr || r->lengthInSamples < 16 || r->lengthInSamples > r->sampleRate * (i == SLOTS ? 120 : 60)) return false;
        AudioBuffer<float> b(2, (int) r->lengthInSamples);
        r->read(&b, 0, b.getNumSamples(), 0, true, true);
        const SpinLock::ScopedLockType l(lock);
        std::swap(slot[i].audio, b); slot[i].rate = r->sampleRate; slot[i].path = f.getFullPathName(); slot[i].playing = false;
        return true;
    }
    void clear(int i)
    {
        const SpinLock::ScopedLockType l(lock);
        slot[i].audio.setSize(0, 0); slot[i].path.clear(); slot[i].playing = false;
    }
    void start(Slot& s) { if (s.audio.getNumSamples() == 0) return; s.pos = 0; s.left = s.mode == TWICE ? 2 : 1; s.fade = 1; s.stopping = false; s.playing = true; }
    void render(AudioBuffer<float>& out, int i, double sr)   // caller holds the lock
    {
        for (auto& s : slot)
        {
            if (const int c = s.command.exchange(0); c == 1) start(s); else if (c == 2) s.stopping = true;
            if (!s.playing) continue;
            const int n = s.audio.getNumSamples(), k = (int) s.pos;
            if (s.stopping) s.fade -= (float) (1.0 / (0.02 * sr));
            if (n == 0 || s.fade <= 0) { s.playing = false; continue; }
            const float f = (float) (s.pos - k), g = s.fade * s.volume.load() / 100.0f;
            for (int c = 0; c < 2; ++c)
                out.addSample(c, i, g * (s.audio.getSample(c, jmin(k, n - 1)) * (1 - f) + s.audio.getSample(c, jmin(k + 1, n - 1)) * f));
            s.pos += s.rate / sr;
            if (s.pos >= n)
            {
                if (s.mode == LOOP || --s.left > 0) s.pos -= n;
                else s.playing = false;
            }
        }
    }
};

// file browser with instant preview
struct Audition : FilePreviewComponent
{
    SampleBank& bank; File current;
    TextButton play { "PLAY" }, stop { "STOP" }; Label name;
    Audition(SampleBank& b) : bank(b)
    {
        addAndMakeVisible(play); addAndMakeVisible(stop); addAndMakeVisible(name);
        play.onClick = [this] { bank.slot[SampleBank::SLOTS].command = 1; };
        stop.onClick = [this] { bank.slot[SampleBank::SLOTS].command = 2; };
        name.setJustificationType(Justification::centred);
        setSize(180, 200);
    }
    ~Audition() override { stop.onClick(); }
    void selectedFileChanged(const File& f) override
    {
        if (f == current || !f.existsAsFile()) return;
        current = f;
        const bool ok = bank.load(SampleBank::SLOTS, f);
        name.setText(ok ? f.getFileName() : String("No preview"), dontSendNotification);
        if (ok) play.onClick();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(8);
        name.setBounds(r.removeFromTop(48));
        play.setBounds(r.removeFromTop(36)); r.removeFromTop(8); stop.setBounds(r.removeFromTop(36));
    }
    static void browse(SampleBank& b, std::unique_ptr<Audition>& view, std::unique_ptr<FileChooser>& chooser, const String& title, std::function<void(File)> done)
    {
        static File folder;
        chooser.reset();
        view = std::make_unique<Audition>(b);
        chooser = std::make_unique<FileChooser>(title, folder, "*.wav;*.mp3", false);
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [&b, done](const FileChooser& fc)
        {
            b.slot[SampleBank::SLOTS].command = 2;
            const auto f = fc.getResult();
            if (f != File()) { folder = f.getParentDirectory(); done(f); }
        }, view.get());
    }
};

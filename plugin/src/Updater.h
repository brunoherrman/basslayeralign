// Updates from GitHub releases. Runs on its own thread, never on the audio thread, and only once an editor was opened.
// The server is not trusted: a download is only offered if it carries our signature and a higher version.
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

class Updater final : private juce::Thread
{
public:
    enum State { idle, checking, current, offline, downloading, ready, installing, restart, failed };
    struct Config { juce::String url, version; const unsigned char* key; juce::File dir; };
    Updater(); explicit Updater (Config);
    ~Updater() override;

    void autoCheck();                        // at most every 12 hours, if the user did not switch it off
    void check();                            // the button
    void install();                          // asks Windows for permission, then swaps the plugin file
    State state() const { return now.load(); }
    juce::String version() const { const juce::ScopedLock l (lock); return found; }
    juce::String self() const { return cfg.version; }
    bool automatic() const; void setAutomatic (bool);
    static bool newer (const juce::String& a, const juce::String& b);   // a > b
    static bool signedByUs (const unsigned char* key, const juce::String& text, const juce::String& sigBase64);
    static juce::String sha256 (juce::InputStream&);
    juce::File file() const { return cfg.dir.getChildFile ("BassLayerAlign-Setup.exe"); }

private:
    void run() override;
    bool fetch (const juce::String& name, juce::OutputStream& to, juce::int64 limit, int& status);
    bool intact() const;                     // file on disk is still the signed one
    Config cfg; std::atomic<State> now { idle }; std::atomic<bool> wantInstall { false }; juce::String found, hash; juce::CriticalSection lock;
    juce::CriticalSection webLock; std::unique_ptr<juce::WebInputStream> web;
};

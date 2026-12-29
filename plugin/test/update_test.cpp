// update_test url version keyhex dir [bad] : what does this copy decide about that server?
#include "../src/Updater.h"
int main (int, char** a)
{
    juce::ScopedJuceInitialiser_GUI gui; juce::MemoryBlock k; k.loadFromHexString (a[3]); static const char* n[] = { "idle", "checking", "current", "offline", "downloading", "ready", "installing", "restart", "failed" };
    Updater u (Updater::Config { a[1], a[2], (const unsigned char*) k.getData(), juce::File (a[4]) }); u.check(); for (int i = 0; i < 300 && (u.state() == Updater::checking || u.state() == Updater::downloading); ++i) juce::Thread::sleep (50);
    printf ("%s %s file %d\n", n[u.state()], u.version().toRawUTF8(), (int) u.file().existsAsFile()); return 0;
}

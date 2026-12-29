#include "Updater.h"
#include "UpdateKey.h"
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#pragma comment (lib, "bcrypt.lib")
#pragma comment (lib, "shell32.lib")
using namespace juce;

#ifndef LA_UPDATE_URL
 #define LA_UPDATE_URL "https://github.com/brunoherrman/basslayeralign/releases/latest/download/"
#endif
#ifndef JucePlugin_VersionString
 #define JucePlugin_VersionString "0.0.0"
#endif

Updater::Updater() : Updater (Config { LA_UPDATE_URL, JucePlugin_VersionString, kUpdateKey, File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("BassLayerAlign") }) {}
Updater::Updater (Config c) : Thread ("BassLayerAlign update"), cfg (std::move (c)) {}
Updater::~Updater() { signalThreadShouldExit(); { const ScopedLock l (webLock); if (web != nullptr) web->cancel(); } stopThread (8000); }

bool Updater::automatic() const { return ! cfg.dir.getChildFile ("no-auto-update").exists(); }
void Updater::setAutomatic (bool b) { auto f = cfg.dir.getChildFile ("no-auto-update"); if (b) f.deleteFile(); else { cfg.dir.createDirectory(); f.create(); } }
void Updater::autoCheck()
{
    if (now != idle || ! automatic() || SystemStats::getEnvironmentVariable ("BASSLAYERALIGN_NO_UPDATE", {}).isNotEmpty()) return;
    auto f = cfg.dir.getChildFile ("last-check"); if (f.exists() && Time::getCurrentTime() - f.getLastModificationTime() < RelativeTime::hours (12) && ! file().existsAsFile()) return;
    check();
}
void Updater::check() { if (isThreadRunning() || now == restart) return; now = checking; startThread (Priority::low); }
void Updater::install() { if (now != ready || isThreadRunning()) return; wantInstall = true; now = installing; startThread(); }

bool Updater::newer (const String& a, const String& b) { auto p = StringArray::fromTokens (a, ".", {}), q = StringArray::fromTokens (b, ".", {}); for (int i = 0; i < 3; ++i) if (p[i].getIntValue() != q[i].getIntValue()) return p[i].getIntValue() > q[i].getIntValue(); return false; }

static bool digest (std::function<int (void*, int)> read, unsigned char (&out)[32])
{
    BCRYPT_ALG_HANDLE a {}; BCRYPT_HASH_HANDLE h {}; bool ok = BCryptOpenAlgorithmProvider (&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash (a, &h, nullptr, 0, nullptr, 0, 0) == 0; HeapBlock<char> b (65536);
    while (ok) { const int n = read (b, 65536); if (n <= 0) break; ok = BCryptHashData (h, (PUCHAR) b.get(), (ULONG) n, 0) == 0; }
    ok = ok && BCryptFinishHash (h, out, 32, 0) == 0; if (h) BCryptDestroyHash (h); if (a) BCryptCloseAlgorithmProvider (a, 0); return ok;
}
String Updater::sha256 (InputStream& in) { unsigned char d[32]; return digest ([&] (void* p, int n) { return in.read (p, n); }, d) ? String::toHexString (d, 32, 0) : String(); }
bool Updater::signedByUs (const unsigned char* key, const String& text, const String& sig)
{
    MemoryOutputStream s; if (! Base64::convertFromBase64 (s, sig) || s.getDataSize() != 64) return false;
    unsigned char d[32]; MemoryInputStream t (text.toRawUTF8(), text.getNumBytesAsUTF8(), false); if (! digest ([&] (void* p, int n) { return t.read (p, n); }, d)) return false;
    struct { BCRYPT_ECCKEY_BLOB head; unsigned char xy[64]; } blob; blob.head = { BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32 }; std::memcpy (blob.xy, key, 64);
    BCRYPT_ALG_HANDLE a {}; BCRYPT_KEY_HANDLE k {}; const bool ok = BCryptOpenAlgorithmProvider (&a, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0 && BCryptImportKeyPair (a, nullptr, BCRYPT_ECCPUBLIC_BLOB, &k, (PUCHAR) &blob, sizeof (blob), 0) == 0 && BCryptVerifySignature (k, nullptr, d, 32, (PUCHAR) s.getData(), 64, 0) == 0;
    if (k) BCryptDestroyKey (k); if (a) BCryptCloseAlgorithmProvider (a, 0); return ok;
}

bool Updater::fetch (const String& name, OutputStream& to, int64 limit, int& status)
{
    { const ScopedLock l (webLock); web = std::make_unique<WebInputStream> (URL (cfg.url + name), false); web->withConnectionTimeout (15000).withNumRedirectsToFollow (8).withExtraHeaders ("User-Agent: BassLayerAlign\r\n"); }
    bool ok = ! threadShouldExit() && web->connect (nullptr); status = web->getStatusCode(); ok = ok && status == 200; HeapBlock<char> b (65536); int64 got = 0; const int64 want = ok ? web->getTotalLength() : -1;
    while (ok) { if (threadShouldExit()) { ok = false; break; } const int n = web->read (b, 65536); if (n < 0 || (got += n) > limit) { ok = false; break; } if (n == 0) break; ok = to.write (b, (size_t) n); }
    ok = ok && got > 0 && (want < 0 || got == want); const ScopedLock l (webLock); web.reset(); return ok;
}
bool Updater::intact() const { FileInputStream in (file()); const ScopedLock l (lock); return in.openedOk() && hash.isNotEmpty() && sha256 (in) == hash; }

void Updater::run()
{
    if (wantInstall.exchange (false))
    {
        // hold the file open so nobody can swap it between the check and the start
        HANDLE keep = CreateFileW (file().getFullPathName().toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (keep == INVALID_HANDLE_VALUE || ! intact()) { if (keep != INVALID_HANDLE_VALUE) CloseHandle (keep); now = failed; return; }
        const auto path = file().getFullPathName(); SHELLEXECUTEINFOW x {}; x.cbSize = sizeof (x); x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC; x.lpVerb = L"runas"; x.lpFile = path.toWideCharPointer(); x.lpParameters = L"/S"; x.nShow = SW_SHOWNORMAL;
        CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); const bool started = ShellExecuteExW (&x) && x.hProcess != nullptr; CoUninitialize();
        if (! started) { CloseHandle (keep); now = ready; return; } // permission refused: the button stays
        DWORD code = 1; while (WaitForSingleObject (x.hProcess, 100) == WAIT_TIMEOUT) if (threadShouldExit()) break;
        GetExitCodeProcess (x.hProcess, &code); CloseHandle (x.hProcess); CloseHandle (keep); if (code == 0) { file().deleteFile(); now = restart; } else now = failed; return;
    }
    cfg.dir.createDirectory(); MemoryOutputStream m; int status = 0; const bool got = fetch ("latest.txt", m, 4096, status); if (threadShouldExit()) return;
    if (! got) { now = status == 404 ? current : offline; return; }
    cfg.dir.getChildFile ("last-check").replaceWithText (cfg.version);
    const auto t = StringArray::fromTokens (m.toString().trim(), " ", {}); const auto text = "BassLayerAlign " + t[0] + " " + t[1];
    if (t.size() != 3 || ! signedByUs (cfg.key, text, t[2])) { now = failed; return; }
    if (! newer (t[0], cfg.version)) { file().deleteFile(); now = current; return; }
    { const ScopedLock l (lock); found = t[0]; hash = t[1]; } if (intact()) { now = ready; return; }
    now = downloading; auto part = cfg.dir.getNonexistentChildFile ("download", ".part"); bool ok = false; { FileOutputStream o (part); ok = o.openedOk() && fetch ("BassLayerAlign-Setup.exe", o, 200 << 20, status); o.flush(); ok = ok && o.getStatus().wasOk(); }
    if (ok) { FileInputStream in (part); ok = in.openedOk() && sha256 (in) == hash; } ok = ok && part.moveFileTo (file()); if (! ok) part.deleteFile(); if (threadShouldExit()) return;
    now = ok ? ready : failed;
}

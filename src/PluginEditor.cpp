#include "PluginEditor.h"

#include "MopsUiData.h"
#include "UiSettings.h"

namespace mops
{

namespace
{

/** Where the Vite dev server lives when MOPS_DEV_SERVER is on. Pointing the plugin at
    it gives you hot reload and browser dev tools while working on the UI. */
const juce::String devServerAddress { "http://localhost:5173/" };

const char* mimeTypeFor (const juce::String& extension)
{
    static const std::unordered_map<juce::String, const char*> types
    {
        { "html",  "text/html" },
        { "js",    "text/javascript" },
        { "mjs",   "text/javascript" },
        { "css",   "text/css" },
        { "json",  "application/json" },
        { "map",   "application/json" },
        { "svg",   "image/svg+xml" },
        { "png",   "image/png" },
        { "jpg",   "image/jpeg" },
        { "jpeg",  "image/jpeg" },
        { "ico",   "image/vnd.microsoft.icon" },
        { "woff",  "font/woff" },
        { "woff2", "font/woff2" },
        { "ttf",   "font/ttf" },
        { "txt",   "text/plain" },
    };

    const auto it = types.find (extension.toLowerCase());
    return it != types.end() ? it->second : "application/octet-stream";
}

std::vector<std::byte> streamToVector (juce::InputStream& stream)
{
    std::vector<std::byte> result (static_cast<size_t> (stream.getTotalLength()));
    stream.setPosition (0);
    [[maybe_unused]] const auto bytesRead = stream.read (result.data(), static_cast<int> (result.size()));
    jassert (bytesRead >= 0 && static_cast<size_t> (bytesRead) == result.size());
    return result;
}

juce::WebBrowserComponent::Resource resourceFromString (const juce::String& text, const char* mimeType)
{
    juce::MemoryInputStream stream { text.toRawUTF8(), text.getNumBytesAsUTF8(), false };
    return { streamToVector (stream), juce::String (mimeType) };
}

/** The UI bundle, unpacked straight out of the binary. */
juce::ZipFile* getUiBundle()
{
    static juce::MemoryInputStream stream { MopsUiData::mops_ui_zip,
                                            static_cast<size_t> (MopsUiData::mops_ui_zipSize),
                                            false };
    static juce::ZipFile bundle { stream };
    return &bundle;
}

const char* const fallbackPage = R"(<!doctype html>
<html><head><meta charset="utf-8"><title>mops</title>
<style>
  body { background:#16181d; color:#e6e8ee; font:14px/1.6 -apple-system, system-ui, sans-serif;
         display:flex; align-items:center; justify-content:center; height:100vh; margin:0; }
  div { max-width: 30em; text-align:center; }
  code { background:#22252c; padding:2px 6px; border-radius:4px; }
</style></head>
<body><div>
  <h2>mops</h2>
  <p>The user interface bundle is missing from this build.</p>
  <p>Build it with <code>npm install &amp;&amp; npm run build</code> in <code>ui/</code>, then build the plugin again.</p>
</div></body></html>)";

} // anonymous namespace

//==============================================================================
bool SinglePageBrowser::pageAboutToLoad (const juce::String& newURL)
{
    return newURL == devServerAddress || newURL == getResourceProviderRoot();
}

//==============================================================================
MopsAudioProcessorEditor::MopsAudioProcessorEditor (MopsAudioProcessor& p)
    : juce::AudioProcessorEditor (&p),
      mopsProcessor (p),
      webView (makeWebOptions())
{
    addAndMakeVisible (webView);

   #if MOPS_DEV_SERVER
    webView.goToURL (devServerAddress);
   #else
    webView.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
   #endif

    setResizable (true, true);
    setResizeLimits (700, 450, 4000, 3000);
    // Wide and tall enough for the library, the patch, a script and its controls at once.
    setSize (1240, 780);

    // A turn belongs to the processor and carries on whether or not there is a window to
    // watch it. This only says where to send what arrives while there is one.
    mopsProcessor.setAiListener ([this] (const juce::var& chat)
    {
        webView.emitEventIfBrowserIsVisible ("aiChanged", chat);
    });
}

MopsAudioProcessorEditor::~MopsAudioProcessorEditor()
{
    mopsProcessor.setAiListener (nullptr);
}

juce::WebBrowserComponent::Options MopsAudioProcessorEditor::makeWebOptions()
{
    // Everything the UI can ask the plugin to do goes through these functions.
    // Each one hands back JSON; nothing else crosses the boundary.
    return juce::WebBrowserComponent::Options {}
        .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
        .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2 {}
            .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                                     .getChildFile ("mops-webview2")))
        .withNativeIntegrationEnabled()
        .withNativeFunction ("getCatalog", [this] (const juce::Array<juce::var>&, auto complete)
        {
            complete (mopsProcessor.getCatalog());
        })
        .withNativeFunction ("rescanScripts", [this] (const juce::Array<juce::var>&, auto complete)
        {
            complete (mopsProcessor.rescanScripts());
        })
        // The library, which the user keeps their scripts in without ever opening the
        // folder it is stored as. Each of these rescans, so what comes back is the
        // catalogue the change left behind.
        .withNativeFunction ("saveScript", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.size() < 3
                          ? juce::var()
                          : mopsProcessor.saveScript (args[0].toString(), args[1].toString(),
                                                      args[2].toString(),
                                                      args.size() > 3 && static_cast<bool> (args[3])));
        })
        .withNativeFunction ("renameScript", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.size() < 2 ? juce::var()
                                      : mopsProcessor.renameScript (args[0].toString(), args[1].toString()));
        })
        .withNativeFunction ("deleteScript", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.deleteScript (args[0].toString()));
        })
        .withNativeFunction ("readScript", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.readScript (args[0].toString()));
        })
        .withNativeFunction ("getDocument", [this] (const juce::Array<juce::var>&, auto complete)
        {
            complete (mopsProcessor.getDocument());
        })
        .withNativeFunction ("applyDocument", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.applyDocument (args[0]));
        })
        .withNativeFunction ("saveDocument", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            if (! args.isEmpty())
                mopsProcessor.saveDocument (args[0]);

            complete (juce::var());
        })
        .withNativeFunction ("setParam", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            if (args.size() >= 3)
                mopsProcessor.setNodeParameter (args[0].toString(), args[1].toString(), static_cast<double> (args[2]));

            complete (juce::var());
        })
        .withNativeFunction ("checkScript", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.checkScript (args[0].toString()));
        })
        .withNativeFunction ("getMacros", [this] (const juce::Array<juce::var>&, auto complete)
        {
            complete (mopsProcessor.getMacros());
        })
        .withNativeFunction ("setMacros", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.setMacros (args[0]));
        })
        .withNativeFunction ("setMacro", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            if (args.size() >= 2)
                mopsProcessor.setMacroValue (static_cast<int> (args[0]), static_cast<double> (args[1]));

            complete (juce::var());
        })
        // A drag has to be bracketed or the host records one straight line instead of
        // the sweep the user just played.
        .withNativeFunction ("beginMacroGesture", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            if (! args.isEmpty())
                mopsProcessor.beginMacroGesture (static_cast<int> (args[0]));

            complete (juce::var());
        })
        .withNativeFunction ("endMacroGesture", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            if (! args.isEmpty())
                mopsProcessor.endMacroGesture (static_cast<int> (args[0]));

            complete (juce::var());
        })
        .withNativeFunction ("getStatus", [this] (const juce::Array<juce::var>&, auto complete)
        {
            complete (mopsProcessor.getStatus());
        })
        .withNativeFunction ("panic", [this] (const juce::Array<juce::var>&, auto complete)
        {
            mopsProcessor.panic();
            complete (juce::var());
        })
        //======================================================================
        // The assistant. Optional: with nothing configured, `getCatalog` says so and
        // none of this is reached, because there is nothing on screen to reach it.
        //
        // The key is the one thing that never crosses in the answering direction --
        // `getAiConfig` says whether there is one and where it came from, and nothing
        // hands it back.
        .withNativeFunction ("getAiConfig", [this] (const juce::Array<juce::var>&, auto complete)
        {
            complete (mopsProcessor.getAiConfig());
        })
        .withNativeFunction ("setAiConfig", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty()
                          ? juce::var()
                          : mopsProcessor.setAiConfig (args[0],
                                                       args.size() > 1 ? args[1].toString() : juce::String(),
                                                       args.size() > 2 && static_cast<bool> (args[2])));
        })
        .withNativeFunction ("getAiChat", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.getAiChat (args[0].toString()));
        })
        .withNativeFunction ("sendAiMessage", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.size() < 2
                          ? juce::var()
                          : mopsProcessor.sendAiMessage (args[0].toString(), args[1].toString(),
                                                         args.size() > 2 ? args[2].toString() : juce::String()));
        })
        .withNativeFunction ("cancelAiTurn", [this] (const juce::Array<juce::var>&, auto complete)
        {
            mopsProcessor.cancelAiTurn();
            complete (juce::var());
        })
        .withNativeFunction ("clearAiChat", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.clearAiChat (args[0].toString()));
        })
        // Three calls rather than one with a verb, because they are three different
        // things to mean: accepting applies, discarding never applied anything, and
        // undoing puts back what accepting replaced.
        .withNativeFunction ("acceptAiProposal", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.size() < 2 ? juce::var()
                                      : mopsProcessor.acceptAiProposal (args[0].toString(), args[1].toString()));
        })
        .withNativeFunction ("discardAiProposal", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.size() < 2 ? juce::var()
                                      : mopsProcessor.discardAiProposal (args[0].toString(), args[1].toString()));
        })
        .withNativeFunction ("undoAiProposal", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.size() < 2 ? juce::var()
                                      : mopsProcessor.undoAiProposal (args[0].toString(), args[1].toString()));
        })
        .withNativeFunction ("listAiChats", [this] (const juce::Array<juce::var>&, auto complete)
        {
            complete (mopsProcessor.listAiChats());
        })
        .withNativeFunction ("deleteAiChat", [this] (const juce::Array<juce::var>& args, auto complete)
        {
            complete (args.isEmpty() ? juce::var() : mopsProcessor.deleteAiChat (args[0].toString()));
        })
        // The only two that reach the plugin and cannot change what it plays: the editor's
        // own layout, stored beside the other settings rather than in the patch.
        .withNativeFunction ("getUiState", [] (const juce::Array<juce::var>&, auto complete)
        {
            complete (UiSettings::read());
        })
        .withNativeFunction ("setUiState", [] (const juce::Array<juce::var>& args, auto complete)
        {
            if (! args.isEmpty())
                UiSettings::write (args[0]);

            complete (juce::var());
        })
        .withResourceProvider ([this] (const auto& url) { return getResource (url); },
                               juce::URL { devServerAddress }.getOrigin());
}

//==============================================================================
std::optional<juce::WebBrowserComponent::Resource> MopsAudioProcessorEditor::getResource (const juce::String& url)
{
    const auto path = url == "/" ? juce::String ("index.html")
                                 : url.fromFirstOccurrenceOf ("/", false, false);

    if (auto* bundle = getUiBundle())
    {
        if (const auto* entry = bundle->getEntry (path))
        {
            if (auto stream = std::unique_ptr<juce::InputStream> (bundle->createStreamForEntry (*entry)))
            {
                return juce::WebBrowserComponent::Resource {
                    streamToVector (*stream),
                    juce::String (mimeTypeFor (path.fromLastOccurrenceOf (".", false, false)))
                };
            }
        }
    }

    if (path == "index.html")
        return resourceFromString (fallbackPage, "text/html");

    return std::nullopt;
}

//==============================================================================
void MopsAudioProcessorEditor::documentChangedExternally()
{
    webView.emitEventIfBrowserIsVisible ("documentChanged", juce::var());
}

void MopsAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff16181d));
}

void MopsAudioProcessorEditor::resized()
{
    webView.setBounds (getLocalBounds());
}

} // namespace mops

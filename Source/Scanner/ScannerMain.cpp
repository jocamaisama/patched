// PATCHED Scanner: scans one plugin file in its own process, so a plugin that
// crashes while being scanned can't take PATCHED (or the DAW) down with it.
//
//   PatchedScanner --format VST3 --file <path or AU identifier> --out <result.xml>
//
// Exit code 0 and a <PLUGINS> file on success; anything else means the plugin failed.

#include <juce_audio_processors/juce_audio_processors.h>

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;

    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::CharPointer_UTF8 (argv[i]));

    auto value = [&args] (const char* key) { const int i = args.indexOf (key); return i >= 0 ? args[i + 1] : juce::String(); };
    const auto formatName = value ("--format"), file = value ("--file"), out = value ("--out");
    if (formatName.isEmpty() || file.isEmpty() || out.isEmpty())
        return 2;

    juce::AudioPluginFormatManager formats;
    juce::addDefaultFormatsToManager (formats);

    for (auto* format : formats.getFormats())
    {
        if (format->getName() != formatName)
            continue;

        juce::OwnedArray<juce::PluginDescription> found;
        format->findAllTypesForFile (found, file);

        juce::XmlElement xml ("PLUGINS");
        for (auto* d : found)
            xml.addChildElement (d->createXml().release());
        return xml.writeTo (juce::File (out)) ? 0 : 3;
    }
    return 4;
}

#pragma once

#include "PluginProcessor.h"

#include <juce_gui_extra/juce_gui_extra.h>

namespace mops
{

/** Keeps the web view on our own page: a patch editor has no business navigating
    off to the internet. */
class SinglePageBrowser final : public juce::WebBrowserComponent
{
public:
    using juce::WebBrowserComponent::WebBrowserComponent;

    bool pageAboutToLoad (const juce::String& newURL) override;
};

//==============================================================================
class MopsAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit MopsAudioProcessorEditor (MopsAudioProcessor&);
    ~MopsAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Called when the host loads a preset behind the UI's back. */
    void documentChangedExternally();

private:
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);
    juce::WebBrowserComponent::Options makeWebOptions();

    // Not "processor": AudioProcessorEditor already has a member of that name.
    MopsAudioProcessor& mopsProcessor;

    SinglePageBrowser webView;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MopsAudioProcessorEditor)
};

} // namespace mops

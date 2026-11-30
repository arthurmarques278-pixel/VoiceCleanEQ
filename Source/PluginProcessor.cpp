#include "PluginProcessor.h"
#include <algorithm>
#include <cmath>

VoiceCleanEQAudioProcessor::VoiceCleanEQAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Parameters", createParameters())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout VoiceCleanEQAudioProcessor::createParameters()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    // Corte de graves (tira ronco de ar-condicionado, rua e mesa)
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "hpf", "Corte de Graves (Hz)", juce::NormalisableRange<float>(40.0f, 180.0f, 1.0f), 85.0f));

    // Ganho de corpo na voz (165 Hz)
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "body", "Encorpar Voz (dB)", juce::NormalisableRange<float>(0.0f, 9.0f, 0.1f), 3.0f));

    // Clareza / Presenca (3.5 kHz)
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "presence", "Clareza (dB)", juce::NormalisableRange<float>(-3.0f, 6.0f, 0.1f), 1.5f));

    // Gate de ruido (limpa chiado nas pausas)
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "gate", "Limpeza de Ruido (dB)", juce::NormalisableRange<float>(-60.0f, -15.0f, 0.5f), -42.0f));

    return { params.begin(), params.end() };
}

void VoiceCleanEQAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = static_cast<juce::uint32>(samplesPerBlock);
    spec.numChannels = static_cast<juce::uint32>(getTotalNumOutputChannels());

    highPassFilter.prepare(spec);
    bodyFilter.prepare(spec);
    presenceFilter.prepare(spec);

    updateFilters();
}

void VoiceCleanEQAudioProcessor::updateFilters()
{
    float hpfFreq = apvts.getRawParameterValue("hpf")->load();
    float bodyGainDb = apvts.getRawParameterValue("body")->load();
    float presenceGainDb = apvts.getRawParameterValue("presence")->load();

    *highPassFilter.state = *juce::dsp::IIR::Coefficients<float>::makeHighPass(currentSampleRate, hpfFreq, 0.707f);
    *bodyFilter.state = *juce::dsp::IIR::Coefficients<float>::makePeakFilter(
        currentSampleRate, 165.0f, 1.1f, juce::Decibels::decibelsToGain(bodyGainDb));
    *presenceFilter.state = *juce::dsp::IIR::Coefficients<float>::makePeakFilter(
        currentSampleRate, 3500.0f, 1.2f, juce::Decibels::decibelsToGain(presenceGainDb));
}

void VoiceCleanEQAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int totalNumInputChannels = getTotalNumInputChannels();
    const int totalNumOutputChannels = getTotalNumOutputChannels();

    for (int i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear(i, 0, buffer.getNumSamples());

    updateFilters();

    juce::dsp::AudioBlock<float> block(buffer);
    juce::dsp::ProcessContextReplacing<float> context(block);

    highPassFilter.process(context);
    bodyFilter.process(context);
    presenceFilter.process(context);

    // Gate suave para atenuar ruido de fundo nas pausas da fala
    const float gateThreshDb = apvts.getRawParameterValue("gate")->load();
    const float threshLinear = juce::Decibels::decibelsToGain(gateThreshDb);
    const float floorGain = juce::Decibels::decibelsToGain(-26.0f);
    const int numSamples = buffer.getNumSamples();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        float peak = 0.0f;
        for (int ch = 0; ch < totalNumInputChannels; ++ch)
            peak = std::max(peak, std::abs(buffer.getSample(ch, sample)));

        const float targetGain = (peak >= threshLinear) ? 1.0f : floorGain;
        const float coeff = (targetGain > currentGateGain) ? 0.01f : 0.0008f; // ataque rapido, soltura suave
        currentGateGain += (targetGain - currentGateGain) * coeff;

        for (int ch = 0; ch < totalNumInputChannels; ++ch)
            buffer.setSample(ch, sample, buffer.getSample(ch, sample) * currentGateGain);
    }
}

void VoiceCleanEQAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void VoiceCleanEQAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState != nullptr && xmlState->hasTagName(apvts.state.getType()))
        apvts.replaceState(juce::ValueTree::fromXml(*xmlState));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new VoiceCleanEQAudioProcessor();
}

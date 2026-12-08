#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>

namespace wangshu::voice {

inline constexpr int SampleRate = 16000;
// Allow the microphone's final returned buffers beyond the 30-second session.
inline constexpr int MaxCaptureSamples = 32 * SampleRate;

namespace detail {
using Peaks = std::array<int,2>;

constexpr std::size_t Block = 640;
constexpr std::size_t FftLength = 2048;
constexpr std::size_t Bands = FftLength/2+1;
constexpr double FrequencyStep = 16000.0/FftLength;
constexpr double Floor = 0.00017782794100389227;
constexpr double Pi = 3.14159265358979323846;

class Spectrum {
    std::array<double,Block> window_{};
    std::array<std::complex<double>,FftLength/2> rotations_{};
    std::array<std::complex<double>,FftLength> data_{};
    std::array<double,Bands> energy_{};

    void transform() {
        for(std::size_t i=1,j=0;i<FftLength;++i){
            auto bit=FftLength/2;
            for(;j&bit;bit>>=1)j^=bit;
            j^=bit;
            if(i<j)std::swap(data_[i],data_[j]);
        }
        for(std::size_t size=2;size<=FftLength;size*=2){
            const auto half=size/2;
            const auto stride=FftLength/size;
            for(std::size_t start=0;start<FftLength;start+=size){
                for(std::size_t k=0;k<half;++k){
                    const auto earlier=data_[start+k];
                    const auto later=rotations_[k*stride]*data_[start+k+half];
                    data_[start+k]=earlier+later;
                    data_[start+k+half]=earlier-later;
                }
            }
        }
    }
    double localPower(int bin) const {
        double sum=0;
        const int low=(std::max)(1,bin-11),high=(std::min)(static_cast<int>(Bands)-1,bin+11);
        for(int i=low;i<=high;++i)sum+=energy_[static_cast<std::size_t>(i)];
        return sum;
    }
    static bool highBand(int index) {
        const auto frequency=index*FrequencyStep;
        return frequency>=1800&&frequency<=6200;
    }
public:
    Spectrum() {
        for(std::size_t n=0;n<Block;++n)window_[n]=.5-.5*std::cos(2*Pi*n/(Block-1));
        for(std::size_t n=0;n<rotations_.size();++n)
            rotations_[n]=std::polar(1.,-2*Pi*n/FftLength);
    }
    std::array<int,2> inspect(const float* pcm,double& rms) {
        double squared=0;
        for(std::size_t i=0;i<Block;++i){
            const auto value=static_cast<double>(pcm[i]);
            squared+=value*value;
            data_[i]=value*window_[i];
        }
        rms=std::sqrt(squared/Block);
        if(rms<Floor)return {};
        std::fill(data_.begin()+Block,data_.end(),0.);
        transform();
        energy_[0]=0;
        double total=0;
        int strongest=0;
        for(int b=1;b<static_cast<int>(Bands);++b){
            const auto power=std::norm(data_[static_cast<std::size_t>(b)]);
            energy_[static_cast<std::size_t>(b)]=power;
            total+=power;
            if(power>energy_[static_cast<std::size_t>(strongest)])strongest=b;
        }
        if(!highBand(strongest)||total==0)return {};
        const auto main=localPower(strongest)/total;
        if(main>=.985)return {strongest,0};
        int second=0;
        for(int b=1;b<static_cast<int>(Bands);++b){
            if(std::abs(b-strongest)>28&&energy_[static_cast<std::size_t>(b)]>energy_[static_cast<std::size_t>(second)])
                second=b;
        }
        if(!highBand(second))return {};
        const auto alternate=localPower(second)/total;
        if((std::min)(main,alternate)<.10||main+alternate<.985)return {};
        return {(std::min)(strongest,second),(std::max)(strongest,second)};
    }
};
}  // namespace detail

// Observes the captured waveform without modifying it. All offsets are PCM frames.
class ToneGuard {
    detail::Spectrum spectrum_;
    std::array<float,detail::Block> block_{};
    std::array<detail::Peaks,MaxCaptureSamples / detail::Block> tail_{};
    detail::Peaks initial_{};
    int frames_ = 0;
    int remainingTailBlocks_ = 0;
    int initialCount_ = 0;
    int wideCount_ = 0;
    int lastBlockedToneEnd_ = 0;
    int speechStart_ = 0;
    double loudestWide_ = 0.;
    bool released_ = false;

    static bool matches(const detail::Peaks& a, const detail::Peaks& b) {
        // Seven FFT bins are 54.6875 Hz.
        return a[0] && b[0] && (a[1] == 0) == (b[1] == 0) &&
            std::abs(a[0] - b[0]) <= 7 && std::abs(a[1] - b[1]) <= 7;
    }

    void inspectBlock() {
        double rms = 0.;
        const auto peaks = spectrum_.inspect(block_.data(), rms);
        if (peaks[0]) {
            tail_[remainingTailBlocks_++] = peaks;
        } else {
            remainingTailBlocks_ = 0;
        }
        if (released_) return;

        if (peaks[0]) {
            if (matches(initial_, peaks)) {
                ++initialCount_;
            } else {
                initial_ = peaks;
                initialCount_ = 1;
            }
            wideCount_ = 0;
            if (blocked()) lastBlockedToneEnd_ = frames_;
            return;
        }

        // A loud tone says nothing about the level of subsequent speech.
        loudestWide_ = (std::max)(loudestWide_, rms);
        if (rms < (std::max)(detail::Floor, loudestWide_ * .1)) {
            wideCount_ = 0;
            return;
        }
        if (++wideCount_ == 3) {
            released_ = true;
            speechStart_ = lastBlockedToneEnd_;
        }
    }

public:
    // Callers keep each capture within MaxCaptureSamples.
    template<typename Sample>
    void accept(const Sample* samples, int count) {
        for (int offset = 0; offset < count; ++offset) {
            const auto index = frames_ % detail::Block;
            if constexpr (sizeof(Sample) == sizeof(short)) {
                block_[index] = samples[offset] / 32768.f;
            } else {
                block_[index] = samples[offset];
            }
            ++frames_;
            if (index + 1 == detail::Block) inspectBlock();
        }
    }

    bool blocked() const { return initialCount_ >= 3 && !released_; }
    bool previewBlocked() const { return initialCount_ > 0 && !released_; }
    int speechStart() const { return speechStart_; }

    // Give the first previews the original PCM cadence. Then hold incomplete
    // blocks and the suffix that still could fit one future terminal peak set.
    int decodableEnd() const {
        constexpr int previewWarmup = 4 * SampleRate;
        if (!released_ || frames_ < previewWarmup) return frames_;
        const int complete = frames_ - frames_ % detail::Block;
        if (!remainingTailBlocks_) return complete;

        auto minimum = tail_[remainingTailBlocks_ - 1];
        auto maximum = minimum;
        int first = remainingTailBlocks_ - 1;
        while (first > 0) {
            const auto& earlier = tail_[first - 1];
            if ((earlier[1] == 0) != (minimum[1] == 0)) break;
            for (std::size_t i = 0; i < earlier.size(); ++i) {
                minimum[i] = (std::min)(minimum[i], earlier[i]);
                maximum[i] = (std::max)(maximum[i], earlier[i]);
            }
            // Two peaks more than 14 bins apart cannot both be within
            // seven bins of the final peak for the same band.
            if (maximum[0] - minimum[0] > 14 || maximum[1] - minimum[1] > 14) break;
            --first;
        }
        return complete - (remainingTailBlocks_ - first) * detail::Block;
    }

    int speechEnd() const {
        if (remainingTailBlocks_ < 8) return frames_;
        const auto& finalPeaks = tail_[remainingTailBlocks_ - 1];
        int first = remainingTailBlocks_ - 1;
        while (first > 0 && matches(finalPeaks, tail_[first - 1])) --first;
        const int blocks = remainingTailBlocks_ - first;
        if (blocks < 8) return frames_;
        return frames_ - frames_ % detail::Block - blocks * detail::Block;
    }
};

}  // namespace wangshu::voice

// SPDX-License-Identifier: MIT
#include "media_codec_adapter.h"

#include <cassert>
#include <string>
#include <vector>

using namespace nvlink::media;

class FakeBackend final : public EncoderBackend {
public:
    FakeBackend(bool hw, MemoryDomain memory, bool zero_copy)
        : caps_{Codec::H264, memory, PixelFormat::Nv12, hw, zero_copy} {}
    const char* name() const noexcept override { return "fake"; }
    BackendCapabilities capabilities() const noexcept override { return caps_; }
    bool available(std::string*) const override { return true; }
    bool encode(const VideoSurface&, EncodedAccessUnit*, std::string*) override { return true; }
private:
    BackendCapabilities caps_;
};

int main() {
    const std::uint8_t data[] = {0};
    VideoSurface host;
    host.width = 1920; host.height = 1080; host.host_data = data; host.host_bytes = 1;
    EncoderRequest request;
    request.width = 1920; request.height = 1080;
    FakeBackend cpu(false, MemoryDomain::Host, false);
    FakeBackend gpu(true, MemoryDomain::Host, false);
    FakeBackend zero_copy_gpu(true, MemoryDomain::Host, true);
    std::string error;

    assert(select_encoder_backend(request, host, {&cpu, &gpu}, &error) == &gpu);
    assert(select_encoder_backend(request, host, {&cpu}, &error) == nullptr);
    request.allow_cpu_fallback = true;
    assert(select_encoder_backend(request, host, {&cpu}, &error) == &cpu);
    assert(select_encoder_backend(request, host, {&gpu, &zero_copy_gpu}, &error)
           == &zero_copy_gpu);

    VideoSurface device = host;
    device.memory = MemoryDomain::CudaDevice;
    device.host_data = nullptr;
    device.handle = 1;
    assert(select_encoder_backend(request, device, {&cpu, &gpu}, &error) == nullptr);
    assert(error.find("implicit") != std::string::npos);

    request.width = 1280;
    assert(select_encoder_backend(request, host, {&cpu, &gpu}, &error) == nullptr);
    return 0;
}

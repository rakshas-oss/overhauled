// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#include "nvenc_backend.h"

#include <cuda.h>
#include <nvEncodeAPI.h>

#include <algorithm>
#include <cstring>
#include <exception>
#include <limits>
#include <mutex>
#include <sstream>
#include <utility>

namespace nvlink::media {
namespace {

std::string nvenc_error(const char* operation, NVENCSTATUS status) {
    std::ostringstream out;
    out << operation << " failed with NVENC status " << static_cast<int>(status);
    return out.str();
}

const GUID* codec_guid(Codec codec) {
    switch (codec) {
    case Codec::H264: return &NV_ENC_CODEC_H264_GUID;
    case Codec::H265: return &NV_ENC_CODEC_HEVC_GUID;
    default: return nullptr;
    }
}

NV_ENC_BUFFER_FORMAT buffer_format(PixelFormat format) {
    switch (format) {
    case PixelFormat::Nv12: return NV_ENC_BUFFER_FORMAT_NV12;
    case PixelFormat::P010: return NV_ENC_BUFFER_FORMAT_YUV420_10BIT;
    default: return NV_ENC_BUFFER_FORMAT_UNDEFINED;
    }
}

class NvencBackend final : public EncoderBackend {
public:
    explicit NvencBackend(const NvencOptions& options) : options_(options) {}
    ~NvencBackend() override { destroy(); }

    bool initialize(std::string* error) {
        if (options_.cuda_context == 0 || options_.width == 0 || options_.height == 0
            || options_.width > 16384 || options_.height > 16384
            || (options_.width & 1U) != 0 || (options_.height & 1U) != 0
            || options_.frame_rate_num == 0 || options_.frame_rate_den == 0
            || options_.bitrate_bits_per_second == 0
            || options_.max_in_flight != 1 || options_.max_output_bytes == 0
            || options_.max_output_bytes > 256U * 1024U * 1024U
            || (options_.pixel_format != PixelFormat::Nv12
                && options_.pixel_format != PixelFormat::P010)) {
            if (error) *error = "NVENC requires a CUDA context, even bounded 4:2:0 dimensions, valid rate/bitrate and max_in_flight=1";
            return false;
        }
        const GUID* guid = codec_guid(options_.codec);
        if (guid == nullptr) {
            if (error) *error = "this NVENC backend currently supports H.264 and H.265 only";
            return false;
        }

        CUresult cu = cuCtxPushCurrent(reinterpret_cast<CUcontext>(options_.cuda_context));
        if (cu != CUDA_SUCCESS) {
            if (error) *error = "could not make the caller-owned CUDA context current";
            return false;
        }
        context_pushed_ = true;

        functions_ = {};
        functions_.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        NVENCSTATUS status = NvEncodeAPICreateInstance(&functions_);
        if (status != NV_ENC_SUCCESS) return fail(error, "NvEncodeAPICreateInstance", status);

        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS open = {};
        open.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        open.deviceType = NV_ENC_DEVICE_TYPE_CUDA;
        open.device = reinterpret_cast<void*>(options_.cuda_context);
        open.apiVersion = NVENCAPI_VERSION;
        status = functions_.nvEncOpenEncodeSessionEx(&open, &encoder_);
        if (status != NV_ENC_SUCCESS) return fail(error, "nvEncOpenEncodeSessionEx", status);

        NV_ENC_PRESET_CONFIG preset = {};
        preset.version = NV_ENC_PRESET_CONFIG_VER;
        preset.presetCfg.version = NV_ENC_CONFIG_VER;
        status = functions_.nvEncGetEncodePresetConfigEx(
            encoder_, *guid, NV_ENC_PRESET_P4_GUID, NV_ENC_TUNING_INFO_LOW_LATENCY, &preset);
        if (status != NV_ENC_SUCCESS) return fail(error, "nvEncGetEncodePresetConfigEx", status);

        preset.presetCfg.frameIntervalP = 1; // no B-frame reorder delay
        preset.presetCfg.gopLength = NVENC_INFINITE_GOPLENGTH;
        preset.presetCfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
        preset.presetCfg.rcParams.averageBitRate = options_.bitrate_bits_per_second;
        preset.presetCfg.rcParams.maxBitRate = options_.bitrate_bits_per_second;
        const std::uint64_t vbv_bits =
            static_cast<std::uint64_t>(options_.bitrate_bits_per_second)
            * options_.frame_rate_den / options_.frame_rate_num;
        preset.presetCfg.rcParams.vbvBufferSize = static_cast<std::uint32_t>(
            std::max<std::uint64_t>(1U, std::min<std::uint64_t>(
                vbv_bits, std::numeric_limits<std::uint32_t>::max())));
        preset.presetCfg.rcParams.vbvInitialDelay = preset.presetCfg.rcParams.vbvBufferSize;

        NV_ENC_INITIALIZE_PARAMS init = {};
        init.version = NV_ENC_INITIALIZE_PARAMS_VER;
        init.encodeGUID = *guid;
        init.presetGUID = NV_ENC_PRESET_P4_GUID;
        init.encodeWidth = options_.width;
        init.encodeHeight = options_.height;
        init.darWidth = options_.width;
        init.darHeight = options_.height;
        init.frameRateNum = options_.frame_rate_num;
        init.frameRateDen = options_.frame_rate_den;
        init.enablePTD = 1;
        init.enableEncodeAsync = 0;
        init.tuningInfo = NV_ENC_TUNING_INFO_LOW_LATENCY;
        init.encodeConfig = &preset.presetCfg;
        status = functions_.nvEncInitializeEncoder(encoder_, &init);
        if (status != NV_ENC_SUCCESS) return fail(error, "nvEncInitializeEncoder", status);

        NV_ENC_CREATE_BITSTREAM_BUFFER bitstream = {};
        bitstream.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        status = functions_.nvEncCreateBitstreamBuffer(encoder_, &bitstream);
        if (status != NV_ENC_SUCCESS) return fail(error, "nvEncCreateBitstreamBuffer", status);
        bitstream_ = bitstream.bitstreamBuffer;
        pop_context(error);
        return true;
    }

    const char* name() const noexcept override { return "nvenc"; }

    BackendCapabilities capabilities() const noexcept override {
        return {options_.codec, MemoryDomain::CudaDevice, options_.pixel_format, true, false};
    }

    bool available(std::string* reason) const override {
        if (encoder_ == nullptr) {
            if (reason) *reason = "NVENC session is not initialized";
            return false;
        }
        return true;
    }

    bool encode(const VideoSurface& surface, EncodedAccessUnit* output,
                std::string* error) override {
        std::lock_guard<std::mutex> guard(mutex_);
        if (error) error->clear();
        if (output == nullptr) {
            if (error) *error = "NVENC output access unit is null";
            return false;
        }
        if (encoder_ == nullptr || surface.memory != MemoryDomain::CudaDevice
            || surface.handle == 0 || surface.width != options_.width
            || surface.height != options_.height
            || surface.format != options_.pixel_format
            || surface.pitch < surface.width * (surface.format == PixelFormat::P010 ? 2U : 1U)) {
            if (error) *error = "NVENC input must be a matching CUDA-device NV12/P010 surface with a valid pitch";
            return false;
        }

        CUresult cu = cuCtxPushCurrent(reinterpret_cast<CUcontext>(options_.cuda_context));
        if (cu != CUDA_SUCCESS) {
            if (error) *error = "could not activate CUDA context for NVENC submission";
            return false;
        }
        context_pushed_ = true;
        output->bytes.clear();

        bool ok = false;
        NV_ENC_REGISTER_RESOURCE registration = {};
        registration.version = NV_ENC_REGISTER_RESOURCE_VER;
        registration.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_CUDADEVICEPTR;
        registration.width = surface.width;
        registration.height = surface.height;
        registration.pitch = surface.pitch;
        registration.resourceToRegister = reinterpret_cast<void*>(surface.handle);
        registration.bufferFormat = buffer_format(surface.format);
        registration.bufferUsage = NV_ENC_INPUT_IMAGE;
        NVENCSTATUS status = functions_.nvEncRegisterResource(encoder_, &registration);
        if (status != NV_ENC_SUCCESS) {
            if (error) *error = nvenc_error("nvEncRegisterResource", status);
            pop_context(error);
            return false;
        }

        NV_ENC_MAP_INPUT_RESOURCE mapped = {};
        mapped.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
        mapped.registeredResource = registration.registeredResource;
        status = functions_.nvEncMapInputResource(encoder_, &mapped);
        if (status != NV_ENC_SUCCESS) {
            if (error) *error = nvenc_error("nvEncMapInputResource", status);
            functions_.nvEncUnregisterResource(encoder_, registration.registeredResource);
            pop_context(error);
            return false;
        }

        NV_ENC_PIC_PARAMS picture = {};
        picture.version = NV_ENC_PIC_PARAMS_VER;
        picture.inputBuffer = mapped.mappedResource;
        picture.bufferFmt = mapped.mappedBufferFmt;
        picture.inputWidth = surface.width;
        picture.inputHeight = surface.height;
        picture.outputBitstream = bitstream_;
        picture.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
        picture.inputTimeStamp = surface.presentation_time;
        if (first_frame_) picture.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR;
        status = functions_.nvEncEncodePicture(encoder_, &picture);
        if (status == NV_ENC_SUCCESS) {
            NV_ENC_LOCK_BITSTREAM lock = {};
            lock.version = NV_ENC_LOCK_BITSTREAM_VER;
            lock.outputBitstream = bitstream_;
            lock.doNotWait = 0;
            status = functions_.nvEncLockBitstream(encoder_, &lock);
            if (status == NV_ENC_SUCCESS) {
                output->codec = options_.codec;
                output->presentation_time = surface.presentation_time;
                output->key_frame = lock.pictureType == NV_ENC_PIC_TYPE_IDR
                    || lock.pictureType == NV_ENC_PIC_TYPE_I;
                const auto* begin = static_cast<const std::uint8_t*>(lock.bitstreamBufferPtr);
                if (lock.bitstreamSizeInBytes > options_.max_output_bytes) {
                    if (error) *error = "NVENC access unit exceeds the configured output bound";
                } else if (lock.bitstreamSizeInBytes == 0 || begin == nullptr) {
                    if (error) *error = "NVENC returned an empty or null encoded access unit";
                } else {
                    // Host allocation can throw. Keep the bitstream unlock, input
                    // unmap/unregister, and CUDA context restoration paths reachable.
                    try {
                        output->bytes.assign(begin, begin + lock.bitstreamSizeInBytes);
                        first_frame_ = false;
                        ok = true;
                    } catch (const std::exception&) {
                        if (error) *error = "could not allocate storage for the encoded NVENC access unit";
                    } catch (...) {
                        if (error) *error = "unexpected failure while copying the encoded NVENC access unit";
                    }
                }
                const NVENCSTATUS unlock_status =
                    functions_.nvEncUnlockBitstream(encoder_, bitstream_);
                if (unlock_status != NV_ENC_SUCCESS) {
                    ok = false;
                    if (error) *error = nvenc_error("nvEncUnlockBitstream", unlock_status);
                }
            } else if (error) {
                *error = nvenc_error("nvEncLockBitstream", status);
            }
        } else if (error) {
            *error = nvenc_error("nvEncEncodePicture", status);
        }

        const NVENCSTATUS unmap_status =
            functions_.nvEncUnmapInputResource(encoder_, mapped.mappedResource);
        const NVENCSTATUS unregister_status =
            functions_.nvEncUnregisterResource(encoder_, registration.registeredResource);
        if (ok && unmap_status != NV_ENC_SUCCESS) {
            ok = false;
            if (error) *error = nvenc_error("nvEncUnmapInputResource", unmap_status);
        }
        if (ok && unregister_status != NV_ENC_SUCCESS) {
            ok = false;
            if (error) *error = nvenc_error("nvEncUnregisterResource", unregister_status);
        }
        pop_context(error);
        return ok;
    }

private:
    bool fail(std::string* error, const char* operation, NVENCSTATUS status) {
        if (error) *error = nvenc_error(operation, status);
        return false;
    }

    void pop_context(std::string* error) {
        if (!context_pushed_) return;
        CUcontext popped = nullptr;
        const CUresult result = cuCtxPopCurrent(&popped);
        context_pushed_ = false;
        if (result != CUDA_SUCCESS && error && error->empty())
            *error = "failed to restore the previous CUDA context";
    }

    void destroy() noexcept {
        if (encoder_ != nullptr) {
            if (bitstream_ != nullptr)
                functions_.nvEncDestroyBitstreamBuffer(encoder_, bitstream_);
            functions_.nvEncDestroyEncoder(encoder_);
            encoder_ = nullptr;
            bitstream_ = nullptr;
        }
        if (context_pushed_) {
            CUcontext popped = nullptr;
            cuCtxPopCurrent(&popped);
            context_pushed_ = false;
        }
    }

    NvencOptions options_;
    std::mutex mutex_;
    bool first_frame_ = true;
    NV_ENCODE_API_FUNCTION_LIST functions_ = {};
    void* encoder_ = nullptr;
    NV_ENC_OUTPUT_PTR bitstream_ = nullptr;
    bool context_pushed_ = false;
};

} // namespace

std::unique_ptr<EncoderBackend> create_nvenc_backend(
    const NvencOptions& options, std::string* error) {
    if (error) error->clear();
    auto backend = std::make_unique<NvencBackend>(options);
    if (!backend->initialize(error)) return nullptr;
    return backend;
}

} // namespace nvlink::media

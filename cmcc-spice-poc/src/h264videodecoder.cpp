#include "h264videodecoder.h"

#include <QDebug>

#include <cstring>
#include <vector>

H264VideoDecoder::H264VideoDecoder() = default;

H264VideoDecoder::~H264VideoDecoder()
{
    if (swsCtx_ != nullptr) {
        sws_freeContext(swsCtx_);
    }
    if (packet_ != nullptr) {
        av_packet_free(&packet_);
    }
    if (hwTransferFrame_ != nullptr) {
        av_frame_free(&hwTransferFrame_);
    }
    if (decodedFrame_ != nullptr) {
        av_frame_free(&decodedFrame_);
    }
    if (parser_ != nullptr) {
        av_parser_close(parser_);
    }
    if (codecCtx_ != nullptr) {
        avcodec_free_context(&codecCtx_);
    }
    if (hwDeviceCtx_ != nullptr) {
        av_buffer_unref(&hwDeviceCtx_);
    }
}

enum AVPixelFormat H264VideoDecoder::getHwFormat(AVCodecContext *ctx,
                                                  const enum AVPixelFormat *pixFmts)
{
    auto *self = static_cast<H264VideoDecoder *>(ctx->opaque);
    for (const enum AVPixelFormat *p = pixFmts; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == self->hwPixFmt_) {
            return *p;
        }
    }
    qWarning() << "[H264VideoDecoder] 解码器候选像素格式里没有协商好的硬解格式,硬解不可用";
    return AV_PIX_FMT_NONE;
}

void H264VideoDecoder::tryEnableHardwareAccel()
{
    // 在解码器(codec_)支持的硬件加速配置里找 VAAPI 那一项——不是所有
    // FFmpeg 构建/所有解码器都有 VAAPI 配置项,遍历失败很正常,不代表出错。
    enum AVPixelFormat negotiatedPixFmt = AV_PIX_FMT_NONE;
    for (int i = 0;; ++i) {
        const AVCodecHWConfig *config = avcodec_get_hw_config(codec_, i);
        if (config == nullptr) {
            break;
        }
        if ((config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) != 0 &&
            config->device_type == AV_HWDEVICE_TYPE_VAAPI) {
            negotiatedPixFmt = config->pix_fmt;
            break;
        }
    }
    if (negotiatedPixFmt == AV_PIX_FMT_NONE) {
        qInfo() << "[H264VideoDecoder] 这份 FFmpeg 构建里 H264 解码器没有 VAAPI 硬解配置,使用软解";
        return;
    }

    AVBufferRef *deviceCtx = nullptr;
    // device 参数传 nullptr 让 FFmpeg 自己找默认的 DRM 渲染节点(一般是
    // /dev/dri/renderD128)——在没有对应 GPU/驱动、或者运行在没有 GPU
    // 直通的虚拟机里的时候,这一步会失败,这是预期内会发生的情况,不当
    // 错误处理,打一行日志退回软解即可。
    int ret = av_hwdevice_ctx_create(&deviceCtx, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0);
    if (ret < 0) {
        char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(ret, errBuf, sizeof(errBuf));
        qInfo() << "[H264VideoDecoder] VAAPI 硬件设备初始化失败,退回软解:" << errBuf;
        return;
    }

    hwDeviceCtx_ = deviceCtx;
    hwPixFmt_ = negotiatedPixFmt;
    codecCtx_->hw_device_ctx = av_buffer_ref(hwDeviceCtx_);
    codecCtx_->opaque = this;
    codecCtx_->get_format = H264VideoDecoder::getHwFormat;
    hwAccelEnabled_ = true;
    qInfo() << "[H264VideoDecoder] VAAPI 硬件解码已启用";
}

void H264VideoDecoder::disableHardwareAccelAndReopenSoftware()
{
    qWarning() << "[H264VideoDecoder] 硬解连续解码失败" << consecutiveHwDecodeErrors_
               << "次,退回软解重新打开解码器";
    // 不复用可能已经带着异常内部状态的 codecCtx_/parser_,整个重新走一遍
    // 打开流程最简单可靠——跟 spiceview.cpp 里分辨率变化时"直接断开重连"
    // 是同一个思路,不在残破状态上继续小修小补。
    opened_ = false;
    hwAccelEnabled_ = false;
    consecutiveHwDecodeErrors_ = 0;
    if (packet_ != nullptr) {
        av_packet_free(&packet_);
    }
    if (hwTransferFrame_ != nullptr) {
        av_frame_free(&hwTransferFrame_);
    }
    if (decodedFrame_ != nullptr) {
        av_frame_free(&decodedFrame_);
    }
    if (parser_ != nullptr) {
        av_parser_close(parser_);
        parser_ = nullptr;
    }
    if (codecCtx_ != nullptr) {
        avcodec_free_context(&codecCtx_);
    }
    if (hwDeviceCtx_ != nullptr) {
        av_buffer_unref(&hwDeviceCtx_);
    }
    hwPixFmt_ = AV_PIX_FMT_NONE;

    codec_ = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (codec_ == nullptr) {
        return;
    }
    codecCtx_ = avcodec_alloc_context3(codec_);
    if (codecCtx_ == nullptr) {
        return;
    }
    // 这里故意不再调 tryEnableHardwareAccel()——既然硬解这条路已经连续
    // 出错,就不要在同一个播放会话里马上又切回去,避免在"硬解失败→软解→
    // 硬解又失败"之间来回抖动。
    if (avcodec_open2(codecCtx_, codec_, nullptr) < 0) {
        qWarning() << "[H264VideoDecoder] 退回软解时 avcodec_open2 失败";
        return;
    }
    parser_ = av_parser_init(AV_CODEC_ID_H264);
    if (parser_ == nullptr) {
        qWarning() << "[H264VideoDecoder] 退回软解时 av_parser_init 失败";
        return;
    }
    decodedFrame_ = av_frame_alloc();
    packet_ = av_packet_alloc();
    opened_ = true;
}

bool H264VideoDecoder::ensureDecoderOpen()
{
    if (opened_) {
        return true;
    }

    codec_ = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (codec_ == nullptr) {
        qWarning() << "[H264VideoDecoder] 找不到 H264 解码器(FFmpeg 编译时未启用?)";
        return false;
    }

    codecCtx_ = avcodec_alloc_context3(codec_);
    if (codecCtx_ == nullptr) {
        return false;
    }

    // 先尝试硬解——成功会设置好 hw_device_ctx/get_format,失败(没有可用
    // GPU/驱动等)只打日志,codecCtx_ 保持不变,下面 avcodec_open2() 走的
    // 就是普通软解路径,两条路径共用同一次 open。
    tryEnableHardwareAccel();

    if (avcodec_open2(codecCtx_, codec_, nullptr) < 0) {
        qWarning() << "[H264VideoDecoder] avcodec_open2 失败";
        return false;
    }

    parser_ = av_parser_init(AV_CODEC_ID_H264);
    if (parser_ == nullptr) {
        qWarning() << "[H264VideoDecoder] av_parser_init 失败";
        return false;
    }

    decodedFrame_ = av_frame_alloc();
    packet_ = av_packet_alloc();

    opened_ = true;
    return true;
}

bool H264VideoDecoder::ensureSwsContext(int width, int height, int avPixFmt)
{
    if (swsCtx_ != nullptr && swsWidth_ == width && swsHeight_ == height &&
        swsSrcFmt_ == avPixFmt) {
        return true; // 尺寸/格式没变,复用已有的转换上下文
    }
    if (swsCtx_ != nullptr) {
        sws_freeContext(swsCtx_);
        swsCtx_ = nullptr;
    }
    // 解码出来的画面(一般是 AV_PIX_FMT_YUV420P)转成 AV_PIX_FMT_BGRA——
    // 这个内存布局跟 QImage::Format_ARGB32 在小端机器上完全一致(字节序
    // B,G,R,A),转换之后可以直接把 sws_scale 的输出写进 QImage 自己的
    // 像素缓冲区,不需要额外再拷贝/转换一次。
    swsCtx_ = sws_getContext(width, height, static_cast<AVPixelFormat>(avPixFmt), width, height,
                              AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    swsWidth_ = width;
    swsHeight_ = height;
    swsSrcFmt_ = avPixFmt;
    return swsCtx_ != nullptr;
}

void H264VideoDecoder::handleDecodedFrame(AVFrame *frame,
                                           const std::function<void(const QImage &)> &onFrame)
{
    if (!ensureSwsContext(frame->width, frame->height, frame->format)) {
        qWarning() << "[H264VideoDecoder] sws_getContext 失败" << frame->width << frame->height;
        return;
    }

    // 不能像之前那样直接把 QImage::bits() 当 sws_scale() 的目标缓冲区用。
    // 这是这次 "malloc(): corrupted top size" / "double free or corruption"
    // 崩溃的真正根因,已经用 valgrind memcheck 在完全脱离 SPICE/VM 的独立
    // 复现程序里精确定位到:
    //   Invalid write of size 8
    //     at sws_scale (libswscale ...)
    //     by H264VideoDecoder::handleDecodedFrame (h264videodecoder.cpp:91,旧代码行号)
    //   Address ... is 0 bytes after a block of size 3,027,200 alloc'd
    //     by QImage::QImage(int, int, Format)
    // 也就是说 sws_scale 确确实实往 QImage 的像素缓冲区末尾之后又多写了
    // 几个字节——libswscale 内部的 SIMD(SSE2/AVX2 等)实现是按向量宽度
    // 成块处理的,对最后一行/最后几个像素可能会越过"宽度*高度*字节数"这个
    // 精确边界多写一点,这是 libswscale 的已知行为,官方也因此建议目标缓冲区
    // 要用 av_image_alloc()/av_malloc() 分配,这两个天然会预留
    // AV_INPUT_BUFFER_PADDING_SIZE 量级的尾部富余空间。而 QImage 的像素
    // 缓冲区是 Qt 自己按"恰好 bytesPerLine*height"字节分配的,完全没有
    // 富余,于是这几个越界字节精确踩进堆上紧挨着的下一个 malloc 块的头部,
    // 造成堆损坏——不是当场崩溃,而是等到后面某次不相关的 malloc/free 遍历
    // 到这块被踩坏的 chunk 元数据时才炸出来,这也是之前"崩溃点看起来和
    // 触发原因完全对不上"、以及"开 ASan 后不崩"(ASan 用红区/影子内存
    // 布局,凑巧没有让这几个越界字节踩到别的活跃分配上)的原因。
    // 修复:让 sws_scale 写进一块用 av_image_alloc() 分配、天然带对齐和
    // padding 的临时缓冲区,再逐行 memcpy 进正常分配的 QImage,彻底避免
    // 越界写到 Qt 自己的堆块上。
    uint8_t *dstData[4] = {nullptr, nullptr, nullptr, nullptr};
    int dstStride[4] = {0, 0, 0, 0};
    int allocSize = av_image_alloc(dstData, dstStride, frame->width, frame->height,
                                    AV_PIX_FMT_BGRA, 32);
    if (allocSize < 0) {
        qWarning() << "[H264VideoDecoder] av_image_alloc 失败" << allocSize;
        return;
    }

    sws_scale(swsCtx_, frame->data, frame->linesize, 0, frame->height, dstData, dstStride);

    QImage image(frame->width, frame->height, QImage::Format_ARGB32);
    const int copyBytesPerLine = frame->width * 4;
    for (int y = 0; y < frame->height; ++y) {
        std::memcpy(image.scanLine(y), dstData[0] + static_cast<size_t>(y) * dstStride[0],
                    static_cast<size_t>(copyBytesPerLine));
    }
    av_freep(&dstData[0]);

    if (onFrame) {
        onFrame(image);
    }
}

void H264VideoDecoder::feed(const uint8_t *data, size_t size,
                             const std::function<void(const QImage &)> &onFrame)
{
    if (!ensureDecoderOpen()) {
        return;
    }

    // av_parser_parse2() 内部的比特读取器为了性能会按固定宽度(比如 8
    // 字节)批量预读,对输入缓冲区末尾可能会读越界几个字节——这是 FFmpeg
    // 对"喂给解码相关 API 的缓冲区"的通用要求(参见 avcodec.h 里
    // AV_INPUT_BUFFER_PADDING_SIZE 的说明),用 valgrind memcheck 复现
    // 确认过(Invalid read of size 8 ... by av_parser_parse2 ... Address
    // ... is N bytes inside a block of size N+6 alloc'd ...
    // QByteArray::mid()):调用方(VideoClient::onReadyRead())传进来的是
    // 从 QByteArray 取的裸指针,末尾没有任何富余字节。这是读越界,不像
    // 之前 sws_scale 那个写越界会直接破坏堆,但仍然是未定义行为,理论上
    // 有极小概率读到下一页未映射内存触发 SIGSEGV。这里统一处理:先拷贝进
    // 一块自己分配、末尾补零 padding 的缓冲区,再喂给 parser,彻底消除
    // 这个隐患。
    std::vector<uint8_t> padded(size + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    if (size > 0) {
        std::memcpy(padded.data(), data, size);
    }

    const uint8_t *cursor = padded.data();
    int remaining = static_cast<int>(size);

    while (remaining > 0) {
        uint8_t *outData = nullptr;
        int outSize = 0;
        int consumed = av_parser_parse2(parser_, codecCtx_, &outData, &outSize, cursor, remaining,
                                         AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        cursor += consumed;
        remaining -= consumed;

        if (outSize == 0) {
            continue; // parser 还在攒数据,凑不出一个完整包
        }

        packet_->data = outData;
        packet_->size = outSize;

        int sendRet = avcodec_send_packet(codecCtx_, packet_);
        if (sendRet < 0) {
            qWarning() << "[H264VideoDecoder] avcodec_send_packet 失败" << sendRet;
            if (hwAccelEnabled_ && ++consecutiveHwDecodeErrors_ >= 5) {
                disableHardwareAccelAndReopenSoftware();
            }
            continue;
        }

        while (true) {
            int recvRet = avcodec_receive_frame(codecCtx_, decodedFrame_);
            if (recvRet == AVERROR(EAGAIN) || recvRet == AVERROR_EOF) {
                break;
            }
            if (recvRet < 0) {
                qWarning() << "[H264VideoDecoder] avcodec_receive_frame 失败" << recvRet;
                if (hwAccelEnabled_ && ++consecutiveHwDecodeErrors_ >= 5) {
                    disableHardwareAccelAndReopenSoftware();
                }
                break;
            }

            consecutiveHwDecodeErrors_ = 0;

            if (hwAccelEnabled_ && decodedFrame_->format == hwPixFmt_) {
                // GPU 解出来的帧(AV_PIX_FMT_VAAPI)本身只是个 VASurface
                // 句柄,不是能直接喂给 sws_scale 的像素数据,要先读回系统
                // 内存——读回来的格式一般是 NV12,ensureSwsContext() 是按
                // frame->format 动态建转换上下文的,不需要为 NV12 单独
                // 处理。
                if (hwTransferFrame_ == nullptr) {
                    hwTransferFrame_ = av_frame_alloc();
                }
                av_frame_unref(hwTransferFrame_);
                int transferRet = av_hwframe_transfer_data(hwTransferFrame_, decodedFrame_, 0);
                if (transferRet < 0) {
                    qWarning() << "[H264VideoDecoder] 硬解帧读回系统内存失败" << transferRet;
                    if (++consecutiveHwDecodeErrors_ >= 5) {
                        disableHardwareAccelAndReopenSoftware();
                    }
                    av_frame_unref(decodedFrame_);
                    continue;
                }
                handleDecodedFrame(hwTransferFrame_, onFrame);
            } else {
                handleDecodedFrame(decodedFrame_, onFrame);
            }
            av_frame_unref(decodedFrame_);
        }
    }
}

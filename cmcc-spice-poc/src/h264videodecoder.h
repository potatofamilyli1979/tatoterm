#pragma once

#include <QImage>

#include <cstddef>
#include <cstdint>
#include <functional>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

// H264VideoDecoder:把裸 H264 Annex-B 字节流(从 TCP 读到多少算多少,不保证
// 每次读到的数据边界正好对齐到一帧/一个 NAL)解码成 QImage 序列。
//
// 用 FFmpeg 内置的原生 H264 解码器(avcodec_find_decoder(AV_CODEC_ID_H264)),
// 不是 libx264——libx264 只有编码器,没有解码器。FFmpeg 自带的原生 h264
// 解码器实现是 LGPL,不涉及 libx264 的 GPL,这也是为什么这条解码链路可以
// 用 LGPL 方式分发给最终用户(跟 host 侧用 GPL 的 libx264 做编码是两回事,
// 编码那份不随客户端分发)。
//
// 用 AVCodecParserContext(av_parser_init(AV_CODEC_ID_H264))负责"从任意
// 切块的字节流里切出完整帧"这件事——TCP 是字节流协议,读到多少算多少,
// parser 内部维护状态,把跨多次 feed() 调用的数据重新拼接/切分成一个个
// 完整的 H264 packet 再喂给解码器,调用方不需要自己关心 NAL/帧边界。
//
// 硬件解码(目前只做 Linux VAAPI):优先尝试用 GPU 做实际的 H264 解码
// (运动补偿/熵解码/去块滤波这几个最耗 CPU 的步骤),但因为 SpiceView 是
// 普通 QWidget + QPainter,不是 QOpenGLWidget,没有"解码结果留在显存里
// 直接上屏"这条路,GPU 解出来的帧(AV_PIX_FMT_VAAPI 格式,内容是一个
// VASurface 句柄,不是真正的像素数据)还是要 av_hwframe_transfer_data()
// 读回系统内存(通常是 NV12),再走后面原本就有的 sws_scale→QImage 那条
// 路——也就是说这是"只把解码这一步挪到 GPU,其余流程不变"的局部优化,
// 不是端到端零拷贝渲染。
//
// 客户端装在最终用户各种机器上,不能假设都有能用的 VAAPI 环境(核显驱动
// 版本、有没有 /dev/dri 渲染节点、是不是在没有 GPU 直通的虚拟机里跑等等
// 情况都可能导致硬解不可用)——ensureDecoderOpen() 里硬解初始化失败会
// 静默退回现在这套纯软解路径,只打一行日志,不影响播放;初始化成功之后
// 如果连续解码报错(GPU 驱动中途出问题、遇到某些它不支持的码流特征等),
// 也会自动关闭硬解、重开一个纯软解的解码器实例,同样只打日志,不会让
// 画面卡死不动。
class H264VideoDecoder
{
public:
    H264VideoDecoder();
    ~H264VideoDecoder();

    H264VideoDecoder(const H264VideoDecoder &) = delete;
    H264VideoDecoder &operator=(const H264VideoDecoder &) = delete;

    // 喂入任意长度的原始字节。解码出来的每一帧(已经转换成 QImage,
    // Format_ARGB32)通过 onFrame 回调交出去——一次 feed() 调用可能触发
    // 0 帧、1 帧或多帧回调(取决于这批字节里实际包含了几个完整帧)。
    void feed(const uint8_t *data, size_t size,
              const std::function<void(const QImage &)> &onFrame);

private:
    bool ensureDecoderOpen();
    // 尝试打开 VAAPI 硬件解码上下文——成功的话设置好 codecCtx_->hw_device_ctx
    // 和 get_format 回调;失败(没有可用的 VAAPI 设备/驱动)只打一行日志,
    // 调用方(ensureDecoderOpen)继续走纯软解,不当成错误处理。
    void tryEnableHardwareAccel();
    // 硬解初始化成功之后,如果实际解码过程中连续报错(比如驱动中途异常、
    // 遇到硬解不支持的码流特征),调这个方法整个重开一个不带硬解的解码器
    // 实例——不复用出问题的 codecCtx_/hwDeviceCtx_,避免带着可能已经损坏
    // 的内部状态继续用。
    void disableHardwareAccelAndReopenSoftware();
    void handleDecodedFrame(AVFrame *frame, const std::function<void(const QImage &)> &onFrame);
    bool ensureSwsContext(int width, int height, int avPixFmt);

    // AVCodecContext::get_format 回调——签名是 FFmpeg 定死的 C 函数指针,
    // 不能带额外的 capture,所以通过 codecCtx_->opaque 把 this 传进来,
    // 在回调内部转型取用 hwPixFmt_。作用是在解码器提供的候选像素格式列表
    // 里,找到我们通过硬件设备协商出来的那个格式(AV_PIX_FMT_VAAPI)并
    // 确认选用它,这是 FFmpeg hwaccel 解码固定的接入方式。
    static enum AVPixelFormat getHwFormat(AVCodecContext *ctx, const enum AVPixelFormat *pixFmts);

    bool opened_ = false;
    const AVCodec *codec_ = nullptr;
    AVCodecContext *codecCtx_ = nullptr;
    AVCodecParserContext *parser_ = nullptr;
    AVFrame *decodedFrame_ = nullptr;
    AVPacket *packet_ = nullptr;

    // 硬件解码相关状态——hwDeviceCtx_ 非空且 hwAccelEnabled_ 为 true 时,
    // decodedFrame_ 里拿到的是 hwPixFmt_ 格式的 GPU 帧,需要先经
    // hwTransferFrame_ 读回系统内存才能喂给 sws_scale。
    AVBufferRef *hwDeviceCtx_ = nullptr;
    bool hwAccelEnabled_ = false;
    enum AVPixelFormat hwPixFmt_ = AV_PIX_FMT_NONE;
    AVFrame *hwTransferFrame_ = nullptr;
    // 硬解开启之后连续解码失败的次数——达到阈值就整个退回软解,归零的
    // 时机是每次成功拿到一帧解码结果。
    int consecutiveHwDecodeErrors_ = 0;

    SwsContext *swsCtx_ = nullptr;
    int swsWidth_ = 0;
    int swsHeight_ = 0;
    int swsSrcFmt_ = -1;
};

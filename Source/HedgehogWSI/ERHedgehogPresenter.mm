#import "ERHedgehogPresenter.h"
#include "hedgehogwsi/hwsi_presenter.h"
#include <chrono>
#include <memory>

using FPresenter = std::shared_ptr<HwsiPresenter>;

// UE 5.9 MetalViewport only uses texture, layer and present on macOS.
// The real CAMetalDrawable belongs exclusively to Hedgehog's worker.
@interface ERHedgehogSlot : NSObject
{
@public
    FPresenter Presenter;
    HwsiPresenterSlot Slot;
    uint64_t Frame;
}
@property(nonatomic, strong) id<MTLCommandQueue> queue;
@property(nonatomic, strong) CAMetalLayer* layer;
@property(nonatomic, strong) id<MTLTexture> texture;
@end

@implementation ERHedgehogSlot
- (void)present
{
    // Unreal calls present from its *scheduled* handler. A marker on the same
    // queue must complete before the other queue can sample the slot.
    id<MTLCommandBuffer> marker = [self.queue commandBuffer];
    marker.label = @"ER Hedgehog render completion";
    [marker addCompletedHandler:^(id<MTLCommandBuffer> completed) {
        if (completed.status == MTLCommandBufferStatusCompleted)
            hwsi_presenter_notify_slot_ready(self->Presenter.get(), self->Slot.slot_index,
                                             self->Slot.generation, self->Frame);
    }];
    [marker commit];
}
@end

@interface ERHedgehogBridge : NSObject<ERHedgehogPresenter>
{
@public
    FPresenter Presenter;
    CAMetalLayer* Output;
    id<MTLCommandQueue> Queue;
    CGSize Size;
}
@end

@implementation ERHedgehogBridge
- (id<CAMetalDrawable>)acquireForLayer:(CAMetalLayer*)layer frame:(uint64_t)frame
{
    if (!CGSizeEqualToSize(layer.drawableSize, Size) || layer.pixelFormat != Output.pixelFormat)
        return nil;
    ERHedgehogSlot* slot = [ERHedgehogSlot new];
    if (hwsi_presenter_acquire_slot(Presenter.get(), 100000000, &slot->Slot) != HWSI_OK)
        return nil;
    slot->Presenter = Presenter;
    slot->Frame = frame;
    slot.texture = (__bridge id<MTLTexture>)slot->Slot.mtl_texture;
    slot.layer = layer;
    slot.queue = Queue;
    return (id<CAMetalDrawable>)slot;
}

- (BOOL)takeFrame:(uint64_t*)frame shown:(double*)time
{
    HwsiPresentReceipt receipt;
    if (!hwsi_presenter_take_receipts(Presenter.get(), &receipt, 1)) return NO;
    *frame = receipt.present_id;
    *time = 0;
    if (receipt.presented_time_ns)
    {
        // Reverse the SDK's media-time to steady-clock conversion.
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        *time = CACurrentMediaTime() + (receipt.presented_time_ns * 1e-9 - std::chrono::duration<double>(now).count());
    }
    return YES;
}

- (void)setDisplaySyncEnabled:(BOOL)enabled
{
    // Both async modes use three drawables. Only the output layer's sync
    // flag differs, so queued frames and their presentation receipts survive.
    Output.displaySyncEnabled = enabled;
}

- (void)detach
{
    [Output removeFromSuperlayer];
}
@end

extern "C" id<ERHedgehogPresenter> ERCreateHedgehogPresenterV3(CAMetalLayer* layer, id<MTLCommandQueue> queue, bool sync)
{
    if (!queue || queue.device != layer.device) return nil;
    HwsiPresenterConfig config;
    hwsi_presenter_default_config(&config);
    switch (layer.pixelFormat)
    {
        case MTLPixelFormatBGRA8Unorm: config.pixel_format = HWSI_PIXEL_FORMAT_BGRA8_UNORM; break;
        case MTLPixelFormatBGRA8Unorm_sRGB: config.pixel_format = HWSI_PIXEL_FORMAT_BGRA8_UNORM_SRGB; break;
        case MTLPixelFormatRGBA16Float: config.pixel_format = HWSI_PIXEL_FORMAT_RGBA16_FLOAT; break;
        case MTLPixelFormatRGB10A2Unorm: config.pixel_format = HWSI_PIXEL_FORMAT_RGB10A2_UNORM; break;
        default: return nil;
    }
    // A child layer keeps Unreal's per-frame displaySyncEnabled writes away
    // from the asynchronous presenter and prevents recursive nextDrawable calls.
    CAMetalLayer* output = [CAMetalLayer layer];
    output.frame = layer.bounds;
    output.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
    output.contentsScale = layer.contentsScale;
    output.colorspace = layer.colorspace;
    output.wantsExtendedDynamicRangeContent = layer.wantsExtendedDynamicRangeContent;
    config.mtl_device = (__bridge void*)layer.device;
    config.ca_metal_layer = (__bridge void*)output;
    config.width = (uint32_t)layer.drawableSize.width;
    config.height = (uint32_t)layer.drawableSize.height;
    // UE only synchronizes the parent layer. Match the launch policy on the
    // actual output too, retaining immediate mode for explicit -NoVSync runs.
    config.mode = sync ? HWSI_PRESENT_MODE_MAILBOX_VSYNC : HWSI_PRESENT_MODE_IMMEDIATE_ASYNC;
    config.enable_presented_telemetry = true;
    HwsiPresenter* presenter = nullptr;
    if (hwsi_presenter_create(&config, &presenter) != HWSI_OK) return nil;
    ERHedgehogBridge* bridge = [ERHedgehogBridge new];
    bridge->Presenter = FPresenter(presenter, hwsi_presenter_destroy);
    bridge->Output = output;
    bridge->Queue = queue;
    bridge->Size = layer.drawableSize;
    [layer addSublayer:output];
    return bridge;
}

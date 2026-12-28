#pragma once
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

// Boundary between the game module and the optional ARC-enabled Metal library.
@protocol ERHedgehogPresenter <NSObject>
- (id<CAMetalDrawable>)acquireForLayer:(CAMetalLayer*)layer frame:(uint64_t)frame;
- (BOOL)takeFrame:(uint64_t*)frame shown:(double*)time;
- (void)setDisplaySyncEnabled:(BOOL)enabled;
- (void)detach;
@end

extern "C" id<ERHedgehogPresenter> ERCreateHedgehogPresenterV3(CAMetalLayer*, id<MTLCommandQueue>, bool);
using ERCreatePresenter = decltype(&ERCreateHedgehogPresenterV3);

#pragma once
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

// Boundary between the editor module and the optional ARC-enabled Metal library.
@protocol ERHedgehogPresenter <NSObject>
- (id<CAMetalDrawable>)acquireForLayer:(CAMetalLayer*)layer frame:(uint64_t)frame;
- (BOOL)takeFrame:(uint64_t*)frame shown:(double*)time;
- (void)detach;
@end

typedef id<ERHedgehogPresenter> (*ERCreatePresenter)(CAMetalLayer*, id<MTLCommandQueue>);

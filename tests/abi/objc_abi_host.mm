#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "awl_objc_bridge.h"

extern "C" {
extern uint32_t awl_objc_compute_score(uint32_t base, uint32_t bonus);
extern int64_t awl_run_objc_interop_checks(void);
}

static int64_t awl_backed_objc_method(void *self, void *cmd, int64_t x) {
  (void)self;
  (void)cmd;
  return static_cast<int64_t>(awl_objc_compute_score(static_cast<uint32_t>(x), 50));
}

int main(void) {
  @autoreleasepool {
    // 1. Objective-C calling verified Awl exported function
    uint32_t s = awl_objc_compute_score(120, 30);
    assert(s == 150);

    // 2. Awl calling Foundation NSString and NSMutableArray via objc_msgSend
    int64_t res = awl_run_objc_interop_checks();
    assert(res == 18);

    // 3. Dynamically register an Objective-C class backed by Awl implementation
    void *cls = awl_objc_allocate_class_pair("AwlDynamicCounter", "NSObject");
    assert(cls != nullptr);
    int32_t added = awl_objc_add_method_i64_i64(cls, "scoreWithBase:", awl_backed_objc_method);
    assert(added == 1);
    awl_objc_register_class_pair(cls);

    Class dynCls = objc_getClass("AwlDynamicCounter");
    assert(dynCls != Nil);
    id inst = [[dynCls alloc] init];
    assert(inst != nil);
    SEL sel = sel_registerName("scoreWithBase:");
    auto fn = reinterpret_cast<int64_t (*)(id, SEL, int64_t)>(objc_msgSend);
    int64_t msg_val = fn(inst, sel, 200);
    assert(msg_val == 250);
    [inst release];

    // 4. Statically exported @objc class emitted by awlc into __DATA,__objc_classlist
    Class staticCls = NSClassFromString(@"AwlStaticBridge");
    assert(staticCls != Nil);
    id staticInst = [[staticCls alloc] init];
    assert(staticInst != nil);
    assert([staticInst isKindOfClass:[NSObject class]]);
    assert([staticInst respondsToSelector:@selector(tripleValue:)]);
    assert([staticInst respondsToSelector:@selector(addPair:b:)]);
    auto fn1 = reinterpret_cast<int64_t (*)(id, SEL, int64_t)>(objc_msgSend);
    auto fn2 = reinterpret_cast<int64_t (*)(id, SEL, int64_t, int64_t)>(objc_msgSend);
    assert(fn1(staticInst, @selector(tripleValue:), 14) == 42);
    assert(fn2(staticInst, @selector(addPair:b:), 19, 23) == 42);

    // 5. Stored @objc ivars (ARM64 Non-Fragile ABI v2 OBJC_IVAR_$_ + _ivar_list_t)
    Ivar counterIvar = class_getInstanceVariable(staticCls, "counter");
    Ivar scaleIvar = class_getInstanceVariable(staticCls, "scale");
    assert(counterIvar != nullptr);
    assert(scaleIvar != nullptr);
    assert(class_getInstanceSize(staticCls) >= 24);
    assert(fn1(staticInst, @selector(incrementBy:), 15) == 15);
    assert(fn1(staticInst, @selector(incrementBy:), 27) == 42);
    auto setScaleFn = reinterpret_cast<void (*)(id, SEL, double)>(objc_msgSend);
    auto scaledCountFn = reinterpret_cast<double (*)(id, SEL)>(objc_msgSend);
    setScaleFn(staticInst, @selector(setScale:), 2.5);
    double sc = scaledCountFn(staticInst, @selector(scaledCount));
    assert(sc > 104.9 && sc < 105.1);
    [staticInst release];
  }
  puts("PASS bidirectional Objective-C <-> Awl ARM64 ABI tests");
  return 0;
}

/*
  ios_shim.mm - iOS early initialization and UIKit touch bridge for Maze of
  Galious.

  Sets the environment variables the rest of the port relies on and moves the
  working directory to the app bundle root so the game's relative asset paths
  ("graphics/...", "rooms/...", "sound/...") resolve on iOS.

  Additionally provides the touch overlay with:

    - mog_ios_horizontal_safe_inset(): the larger horizontal safe-area inset
      so both control groups clear the device cutout in either orientation.

    - mog_ios_uikit_touch_install(): a fallback touch capture path. A custom
      UIGestureRecognizer subclass on SDL's view reports raw touches to the
      overlay without consuming them (cancelsTouchesInView=NO, never leaves
      the Possible state), for environments (LiveContainer) where UIKit touch
      delivery to SDL2's own view handling diverges from the simulator.

  Env vars:
    SDL12COMPAT_HIGHDPI=1         - use native drawable pixels for scaling.
    SDL12COMPAT_SCALE_METHOD=nearest - nearest-neighbour (pixel-perfect) video
                                   output.
    SDL_TOUCH_MOUSE_EVENTS=0     - SDL2 hint: do not synthesize mouse events
                                   from finger touches.
    SDL_MOUSE_TOUCH_EVENTS=0     - SDL2 hint: do not synthesize touch events
                                   from mouse.
*/
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import <GameController/GameController.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h>
#include "ios_touch.h"
#include "ios_save.h"
#include "ios_text.h"
#include "ios_code.h"
#include "ios_preferences.h"

extern "C" void SDL12COMPAT_NSLog(const char *prefix, const char *text)
{
    fprintf(stderr, "%s%s\n", prefix ? prefix : "", text);
}

extern "C" void error_dialog(const char *message)
{
    SDL12COMPAT_NSLog(NULL, message);
}

void
mog_ios_early_init(void)
{
    setenv("SDL12COMPAT_HIGHDPI", "1", 0);
    setenv("SDL12COMPAT_SCALE_METHOD", "nearest", 0);
    setenv("SDL_TOUCH_MOUSE_EVENTS", "0", 0);
    setenv("SDL_MOUSE_TOUCH_EVENTS", "0", 0);

    NSString *res = [[NSBundle mainBundle] resourcePath];
    if (res != nil) {
        chdir([res fileSystemRepresentation]);
    }

    mog_ios_load_audio_preferences();

    // UIKit can send these during SDL_PumpEvents, even between simulation
    // steps. The callback flushes a completed snapshot, not live game state.
    NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
    for (NSString *name in @[UIApplicationWillResignActiveNotification,
                             UIApplicationDidEnterBackgroundNotification]) {
        [center addObserverForName:name object:nil queue:[NSOperationQueue mainQueue]
                       usingBlock:^(NSNotification *note) {
            mog_ios_flush_autosave();
        }];
    }
}

static UIView *
touch_view(void)
{
    UIApplication *app = [UIApplication sharedApplication];
    Class sdlViewClass = NSClassFromString(@"SDL_uikitview");
    for (UIWindow *window in app.windows) {
        UIView *view = window.rootViewController.view;
        if ([view isKindOfClass:sdlViewClass]) {
            return view;
        }
    }
    return app.windows.firstObject.rootViewController.view;
}

UIViewController *mog_ios_game_controller()
{
    return touch_view().window.rootViewController;
}

int
mog_ios_horizontal_safe_inset(void)
{
    @autoreleasepool {
        UIView *view = touch_view();
        if (view == nil) {
            return 0;
        }
        UIEdgeInsets insets = view.safeAreaInsets;
        return (int)ceil(fmax(insets.left, insets.right));
    }
}

/* ------------------------------------------------------------------ */
/* UIKit fallback touch observer */

/* A gesture recognizer that reports raw touches but never recognizes, so it
   never steals them from SDL's own view handling. */
@interface MOGTouchObserver : UIGestureRecognizer
@end

@implementation MOGTouchObserver

- (void)report:(NSSet<UITouch *> *)touches phase:(int)phase
{
    UIView *view = self.view;
    if (view == nil) {
        return;
    }
    for (UITouch *touch in touches) {
        CGPoint point = [touch locationInView:view];
        mog_ios_uikit_touch_cb(phase, (int)floor(point.x), (int)floor(point.y),
                               (long long)(uintptr_t)touch);
    }
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:0];
    [super touchesBegan:touches withEvent:event];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:1];
    [super touchesMoved:touches withEvent:event];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:2];
    [super touchesEnded:touches withEvent:event];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    [self report:touches phase:3];
    [super touchesCancelled:touches withEvent:event];
}

@end

// SDL's GCKeyboard callback otherwise pushes into sdl12-compat from a
// background queue, which can invert the two event queue locks while UIKit
// sends keyboard events. Serialize these callbacks with SDL's main pump.
static void
configure_hardware_keyboard()
{
    [GCKeyboard coalescedKeyboard].handlerQueue = dispatch_get_main_queue();
    [[NSNotificationCenter defaultCenter] addObserverForName:GCKeyboardDidConnectNotification
        object:nil queue:nil usingBlock:^(NSNotification *note) {
            GCKeyboard *keyboard = note.object;
            dispatch_async(dispatch_get_main_queue(), ^{
                keyboard.handlerQueue = dispatch_get_main_queue();
            });
        }];
}

static int UIKitObserverInstalled = 0;

void
mog_ios_uikit_touch_install(void)
{
    if (UIKitObserverInstalled) {
        return;
    }

    @autoreleasepool {
        UIView *target = touch_view();
        if (target == nil) {
            return;  /* retried on the next draw call */
        }

        MOGTouchObserver *obs =
            [[MOGTouchObserver alloc] initWithTarget:nil action:nil];
        obs.cancelsTouchesInView = NO;
        obs.delaysTouchesBegan = NO;
        obs.delaysTouchesEnded = NO;
        [target addGestureRecognizer:obs];
        /* intentionally not released: the view retains it and it must live
           for the whole app session (also keeps this ARC-safe) */

        configure_hardware_keyboard();
        UIKitObserverInstalled = 1;
        NSLog(@"ios_touch: UIKit fallback touch observer installed");
    }
}

/* ------------------------------------------------------------------ */
/* Native control skin. SDL remains the sole owner of hit testing. */

@interface MOGOutlineControl : UIView {
    UIStackView *_face;
    UIView *_pressWash;
    UILabel *_label;
    UIImageView *_glyph;
    NSString *_symbol;
    MogIosControlStyle _style;
    BOOL _pressed;
    CGFloat _pointSize;
}
- (instancetype)initWithControl:(const MogIosControlVisual &)control;
- (void)setControlPressed:(BOOL)pressed animated:(BOOL)animated;
@end

@implementation MOGOutlineControl

- (instancetype)initWithControl:(const MogIosControlVisual &)control
{
    self = [super initWithFrame:CGRectZero];
    if (!self) return nil;
    _style = control.style;
    _pointSize = -1;
    self.userInteractionEnabled = NO;
    self.hidden = YES;
    self.backgroundColor = UIColor.clearColor;
    self.layer.borderWidth = 1.0 / UIScreen.mainScreen.scale;
    self.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.48].CGColor;
    // A dark keyline keeps the border legible on bright tiles without filling the button.
    self.layer.shadowColor = UIColor.blackColor.CGColor;
    self.layer.shadowRadius = 0;
    self.layer.shadowOffset = CGSizeMake(0, 1.0 / UIScreen.mainScreen.scale);
    self.layer.shadowOpacity = 0.65;

    _pressWash = [[UIView alloc] initWithFrame:self.bounds];
    _pressWash.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _pressWash.backgroundColor = [UIColor colorWithRed:0.76 green:0.87 blue:1.0 alpha:1.0];
    _pressWash.alpha = 0;
    [self addSubview:_pressWash];

    _face = [[UIStackView alloc] init];
    _face.alignment = UIStackViewAlignmentCenter;
    _face.spacing = 3;
    _face.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_face];
    [NSLayoutConstraint activateConstraints:@[
        [_face.centerXAnchor constraintEqualToAnchor:self.centerXAnchor],
        [_face.centerYAnchor constraintEqualToAnchor:self.centerYAnchor]
    ]];

    if (control.symbol) {
        _symbol = [@(control.symbol) copy];
        _glyph = [[UIImageView alloc] init];
        _glyph.tintColor = UIColor.whiteColor;
        [_face addArrangedSubview:_glyph];
#if !__has_feature(objc_arc)
        [_glyph release];
#endif
    }
    if (control.label) {
        _label = [[UILabel alloc] init];
        _label.text = @(control.label);
        _label.textColor = UIColor.whiteColor;
        [_face addArrangedSubview:_label];
#if !__has_feature(objc_arc)
        [_label release];
#endif
    }
    _face.layer.shadowColor = UIColor.blackColor.CGColor;
#if !__has_feature(objc_arc)
    [_face release];
    [_pressWash release];
#endif
    return self;
}

#if !__has_feature(objc_arc)
- (void)dealloc
{
    [_symbol release];
    [super dealloc];
}
#endif

- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGFloat height = CGRectGetHeight(self.bounds);
    const CGFloat radius = _style == MOG_CONTROL_DIRECTION ? MIN(13, height / 2) : height / 2;
    self.layer.cornerRadius = radius;
    _pressWash.layer.cornerRadius = radius;
    const CGFloat size = round(height * (_style == MOG_CONTROL_PILL ? 0.32 : 0.30));
    if (size <= 0 || size == _pointSize) return;
    _pointSize = size;
    _label.font = [UIFont systemFontOfSize:size weight:UIFontWeightSemibold];
    if (_symbol) {
        UIImageSymbolConfiguration *config = [UIImageSymbolConfiguration
            configurationWithPointSize:_label ? size * 0.83 : size weight:UIImageSymbolWeightSemibold];
        _glyph.image = [UIImage systemImageNamed:_symbol withConfiguration:config];
    }
}

- (void)setControlPressed:(BOOL)pressed animated:(BOOL)animated
{
    if (_pressed == pressed) return;
    _pressed = pressed;
    void (^update)(void) = ^{
        self->_pressWash.alpha = pressed ? 0.10 : 0;
        self.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:pressed ? 0.85 : 0.48].CGColor;
        self->_face.transform = pressed ? CGAffineTransformMakeScale(0.91, 0.91) : CGAffineTransformIdentity;
    };
    if (animated && !UIAccessibilityIsReduceMotionEnabled()) {
        [UIView animateWithDuration:pressed ? 0.08 : 0.15 delay:0
                            options:UIViewAnimationOptionBeginFromCurrentState | UIViewAnimationOptionCurveEaseOut
                         animations:update completion:nil];
    } else {
        [UIView performWithoutAnimation:update];
    }
}
@end

static UIView *NativeOverlay;

int
mog_ios_uikit_prepare_overlay(void)
{
    if (![NSThread isMainThread]) return 0;
    if (NativeOverlay.superview.window) return 1;
    @autoreleasepool {
        UIView *target = touch_view();
        if (!target.window) return 0;
        if (!NativeOverlay) {
            NativeOverlay = [[UIView alloc] initWithFrame:target.bounds];
            NativeOverlay.userInteractionEnabled = NO;
            NativeOverlay.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        }
        NativeOverlay.frame = target.bounds;
        [target addSubview:NativeOverlay];
        return 1;
    }
}

int
mog_ios_uikit_draw_controls(const MogIosControlVisual *controls, int count)
{
    if (!mog_ios_uikit_prepare_overlay()) return 0;
    @autoreleasepool {
        static NSMutableArray<MOGOutlineControl *> *views;
        if (!views) {
            views = [[NSMutableArray alloc] initWithCapacity:count];
            for (int i = 0; i < count; ++i) {
                MOGOutlineControl *view = [[MOGOutlineControl alloc] initWithControl:controls[i]];
                [views addObject:view];
                [NativeOverlay addSubview:view];
#if !__has_feature(objc_arc)
                [view release];
#endif
            }
        }
        for (int i = 0; i < count; ++i) {
            MOGOutlineControl *view = views[i];
            const MogIosControlVisual &control = controls[i];
            if (!control.visible) {
                if (!view.hidden) view.hidden = YES;
                [view setControlPressed:NO animated:NO];
                continue;
            }
            CGRect frame = CGRectMake(control.x, control.y, control.width, control.height);
            if (!CGRectEqualToRect(view.frame, frame)) view.frame = frame;
            [view setControlPressed:control.pressed animated:!view.hidden];
            if (view.hidden) view.hidden = NO;
        }
        return 1;
    }
}

@interface MOGGameText : UIView {
    UILabel *_label;
    MogIosTextStyle _style;
    CGFloat _pointSize;
}
- (void)updateWithVisual:(const MogIosTextVisual &)visual;
@end

@implementation MOGGameText

- (instancetype)init
{
    self = [super initWithFrame:CGRectZero];
    if (!self) return nil;
    self.clipsToBounds = YES;
    _pointSize = -1;
    _label = [[UILabel alloc] initWithFrame:CGRectZero];
    _label.lineBreakMode = NSLineBreakByClipping;
    _label.layer.shadowColor = UIColor.blackColor.CGColor;
    _label.layer.shadowOffset = CGSizeMake(0, 1);
    _label.layer.shadowRadius = 1;
    _label.layer.shadowOpacity = 0.7;
    [self addSubview:_label];
#if !__has_feature(objc_arc)
    [_label release];
#endif
    return self;
}

- (void)updateWithVisual:(const MogIosTextVisual &)v
{
    const CGRect clip = CGRectMake(v.clip_x, v.clip_y, v.clip_width, v.clip_height);
    if (!CGRectEqualToRect(self.frame, clip)) self.frame = clip;
    const CGRect frame = CGRectMake(v.x - clip.origin.x, v.y - clip.origin.y, v.width, v.height);
    if (!CGRectEqualToRect(_label.frame, frame)) _label.frame = frame;
    const CGFloat size = round(v.height * ((v.style == MOG_TEXT_NUMBER || v.style == MOG_TEXT_NOTICE) ? 0.84 : 0.94));
    if (_pointSize != size || _style != v.style) {
        _pointSize = size;
        _style = v.style;
        const bool strong = v.style != MOG_TEXT_BODY;
        _label.font = v.style == MOG_TEXT_NUMBER
            ? [UIFont monospacedDigitSystemFontOfSize:size weight:UIFontWeightSemibold]
            : [UIFont systemFontOfSize:size weight:strong ? UIFontWeightSemibold : UIFontWeightMedium];
        _label.textColor = v.style == MOG_TEXT_HUD
            ? [UIColor colorWithRed:0.88 green:0.92 blue:0.98 alpha:1.0] : UIColor.whiteColor;
        if (v.style == MOG_TEXT_NOTICE) {
            _label.backgroundColor = [UIColor colorWithRed:0.05 green:0.08 blue:0.12 alpha:0.88];
            _label.layer.cornerRadius = v.height / 2;
        } else {
            _label.backgroundColor = UIColor.clearColor;
            _label.layer.cornerRadius = 0;
        }
    }
    const NSTextAlignment alignment = v.centered ? NSTextAlignmentCenter : NSTextAlignmentLeft;
    if (_label.textAlignment != alignment) _label.textAlignment = alignment;
    NSString *text = [NSString stringWithUTF8String:v.text];
    if (![_label.text isEqualToString:text]) _label.text = text;
}
@end

void
mog_ios_uikit_draw_text(const MogIosTextVisual *labels, size_t count)
{
    if (!NativeOverlay.superview.window) return;
    @autoreleasepool {
        static NSMutableArray<MOGGameText *> *views;
        if (!views) views = [[NSMutableArray alloc] init];
        for (size_t i = 0; i < count; ++i) {
            if (i == views.count) {
                MOGGameText *view = [[MOGGameText alloc] init];
                [views addObject:view];
                // Text is part of the game image; control outlines sit on top.
                [NativeOverlay insertSubview:view atIndex:i];
#if !__has_feature(objc_arc)
                [view release];
#endif
            }
            MOGGameText *view = views[i];
            [view updateWithVisual:labels[i]];
            if (view.hidden) view.hidden = NO;
        }
        for (size_t i = count; i < views.count; ++i) {
            if (!views[i].hidden) views[i].hidden = YES;
        }
    }
}

static BOOL CodePromptVisible;

bool mog_ios_code_prompt_visible()
{
    return CodePromptVisible;
}

bool mog_ios_show_code_prompt(bool spell)
{
    @autoreleasepool {
        UIViewController *controller = touch_view().window.rootViewController;
        if (!controller || controller.presentedViewController || CodePromptVisible) return false;
        UIAlertController *alert = [UIAlertController
            alertControllerWithTitle:spell ? @"输入咒语" : @"输入游戏密码"
            message:spell ? @"在原版要求咒语的地点输入，有效条件不变。" : @"输入或粘贴 45 位英文字母和数字。密码会恢复对应的道具与进度。"
            preferredStyle:UIAlertControllerStyleAlert];
        [alert addTextFieldWithConfigurationHandler:^(UITextField *field) {
            field.placeholder = spell ? @"咒语" : @"45 位游戏密码";
            field.keyboardType = UIKeyboardTypeASCIICapable;
            field.autocapitalizationType = UITextAutocapitalizationTypeAllCharacters;
            field.autocorrectionType = UITextAutocorrectionTypeNo;
            field.spellCheckingType = UITextSpellCheckingTypeNo;
            field.smartDashesType = UITextSmartDashesTypeNo;
            field.font = [UIFont monospacedSystemFontOfSize:15 weight:UIFontWeightMedium];
        }];
        UITextField *field = alert.textFields.firstObject;
        [alert addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel
            handler:^(UIAlertAction *action) { CodePromptVisible = NO; }]];
        [alert addAction:[UIAlertAction actionWithTitle:spell ? @"确定" : @"载入" style:UIAlertActionStyleDefault
            handler:^(UIAlertAction *action) {
                mog_ios_submit_code(spell, field.text.UTF8String);
                CodePromptVisible = NO;
            }]];
        CodePromptVisible = YES;
        mog_ios_touch_release_all();
        alert.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
        [controller presentViewController:alert animated:YES completion:nil];
        return true;
    }
}

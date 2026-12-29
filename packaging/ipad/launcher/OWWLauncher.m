/* OWWLauncher.m - see OWWLauncher.h.
 *
 * Runs on the main thread before SDL creates its window: SDL2's iOS
 * delegate calls main() from applicationDidFinishLaunching, so the
 * launcher puts up its own window and spins the run loop until the
 * player picks an edition, then hands control back to the engine.
 */
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <CoreImage/CoreImage.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <stdlib.h>

#include "OWWLauncher.h"

/* iOS 27 scene lifecycle (TN3187): apps built with the 27 SDK fail to
 * launch without a scene manifest, and SDL2 2.32 has no scene support:
 * it creates its window with initWithFrame: and never gives it a scene,
 * so the window would stay invisible in a scene-based app. The scene
 * delegate below records the app's window scene, a makeKeyAndVisible
 * hook attaches sceneless windows to it (or parks them until the scene
 * connects), and scene lifecycle callbacks forward to the app delegate
 * methods UIKit no longer calls itself. SDL is untouched. */
static UIWindowScene *OWWWindowScene;
static NSMutableArray<UIWindow *> *OWWPendingWindows;

@interface OWWSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property (nonatomic, strong) UIWindow *window;
@end

@implementation OWWSceneDelegate

+ (void)load {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        Method original = class_getInstanceMethod([UIWindow class], @selector(makeKeyAndVisible));
        Method hooked = class_getInstanceMethod([UIWindow class], @selector(oww_makeKeyAndVisible));
        method_exchangeImplementations(original, hooked);
    });
}

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session
      options:(UISceneConnectionOptions *)connectionOptions {
    if (![scene isKindOfClass:[UIWindowScene class]]) return;
    OWWWindowScene = (UIWindowScene *)scene;
    for (UIWindow *window in OWWPendingWindows) {
        if (!window.windowScene) window.windowScene = OWWWindowScene;
    }
    [OWWPendingWindows removeAllObjects];
}

- (void)forwardToAppDelegate:(SEL)selector {
    id<UIApplicationDelegate> delegate = [UIApplication sharedApplication].delegate;
    if ([delegate respondsToSelector:selector]) {
        ((void (*)(id, SEL, UIApplication *))objc_msgSend)(delegate, selector,
                                                            [UIApplication sharedApplication]);
    }
}

- (void)sceneDidBecomeActive:(UIScene *)scene {
    extern void Sys_iOSSetApplicationActive(bool active);
    Sys_iOSSetApplicationActive(true);
    [self forwardToAppDelegate:@selector(applicationDidBecomeActive:)];
}

- (void)sceneWillResignActive:(UIScene *)scene {
    extern void Sys_iOSSetApplicationActive(bool active);
    Sys_iOSSetApplicationActive(false);
    [self forwardToAppDelegate:@selector(applicationWillResignActive:)];
}

- (void)sceneDidEnterBackground:(UIScene *)scene {
    extern void Com_WriteConfig(void);
    Com_WriteConfig();
    [self forwardToAppDelegate:@selector(applicationDidEnterBackground:)];
}

- (void)sceneWillEnterForeground:(UIScene *)scene {
    [self forwardToAppDelegate:@selector(applicationWillEnterForeground:)];
}

@end

@implementation UIWindow (OWWSceneAdoption)

- (void)oww_makeKeyAndVisible {
    if (!self.windowScene) {
        if (OWWWindowScene) {
            self.windowScene = OWWWindowScene;
        } else {
            if (!OWWPendingWindows) OWWPendingWindows = [NSMutableArray array];
            if (![OWWPendingWindows containsObject:self]) [OWWPendingWindows addObject:self];
        }
    }
    [self oww_makeKeyAndVisible]; /* the original implementation, post-swizzle */
}

@end

static NSArray<NSString *> *OWWArchiveNames(void) {
    return @[ @"War3.mpq", @"War3Local.mpq", @"War3x.mpq", @"War3xLocal.mpq", @"Deprecated.mpq" ];
}

@interface OWWLauncherViewController : UIViewController <UIDocumentPickerDelegate>
@property (nonatomic, copy) NSString *documentsDir;
@property (nonatomic) BOOL done;
@property (nonatomic) BOOL editionTFT;
@end

@implementation OWWLauncherViewController {
    UIImageView *_rocView;
    UIImageView *_tftView;
    UIImage *_rocColor;
    UIImage *_rocGray;
    UIImage *_tftColor;
    UIImage *_tftGray;
    CAShapeLayer *_rocMask;
    CAShapeLayer *_tftMask;
    CAShapeLayer *_seamLayer;
    UILabel *_rocTitle;
    UILabel *_tftTitle;
    UILabel *_hintLabel;
    UIView *_settingsPanel;
    UILabel *_statusLabel;
    UIButton *_settingsButton;
    NSInteger _selected; /* -1 none, 0 RoC, 1 TfT */
    BOOL _settingsOpen;
}

- (UIImage *)desaturated:(UIImage *)image {
    if (!image) return nil;
    CIImage *input = [CIImage imageWithCGImage:image.CGImage];
    CIFilter *filter = [CIFilter filterWithName:@"CIColorControls"];
    [filter setValue:input forKey:kCIInputImageKey];
    [filter setValue:@0.0 forKey:kCIInputSaturationKey];
    [filter setValue:@-0.02 forKey:kCIInputBrightnessKey];
    CIContext *context = [CIContext contextWithOptions:nil];
    CGImageRef output = [context createCGImage:filter.outputImage fromRect:input.extent];
    UIImage *result = [UIImage imageWithCGImage:output scale:image.scale orientation:image.imageOrientation];
    CGImageRelease(output);
    return result;
}

- (UIImage *)artNamed:(NSString *)name fallbackColors:(NSArray<UIColor *> *)colors {
    NSString *path = [[NSBundle mainBundle] pathForResource:name ofType:@"jpg"];
    if (!path) path = [self.documentsDir stringByAppendingPathComponent:[name stringByAppendingPathExtension:@"jpg"]];
    UIImage *image = [UIImage imageWithContentsOfFile:path];
    if (image) return image;
    /* No local art (game artwork is never shipped in the repo): a dark
     * gradient in the edition's colors stands in. */
    CGSize size = CGSizeMake(800, 1000);
    UIGraphicsBeginImageContextWithOptions(size, YES, 1.0);
    CGContextRef ctx = UIGraphicsGetCurrentContext();
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    NSMutableArray *cgColors = [NSMutableArray array];
    for (UIColor *color in colors) [cgColors addObject:(id)color.CGColor];
    CGGradientRef gradient = CGGradientCreateWithColors(space, (__bridge CFArrayRef)cgColors, NULL);
    CGContextDrawLinearGradient(ctx, gradient, CGPointZero, CGPointMake(size.width, size.height), 0);
    CGGradientRelease(gradient);
    CGColorSpaceRelease(space);
    UIImage *result = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    return result;
}

- (BOOL)archivePresent:(NSString *)name {
    NSFileManager *fm = [NSFileManager defaultManager];
    for (NSString *entry in [fm contentsOfDirectoryAtPath:self.documentsDir error:nil]) {
        if ([entry caseInsensitiveCompare:name] == NSOrderedSame) return YES;
    }
    return NO;
}

- (BOOL)rocReady {
    return [self archivePresent:@"War3.mpq"] && [self archivePresent:@"War3Local.mpq"];
}

- (BOOL)tftReady {
    return [self rocReady] && [self archivePresent:@"War3x.mpq"] && [self archivePresent:@"War3xLocal.mpq"];
}

- (UILabel *)titleLabel:(NSString *)text {
    UILabel *label = [[UILabel alloc] init];
    label.text = text;
    label.textColor = [UIColor colorWithRed:1.0 green:0.84 blue:0.35 alpha:1.0];
    label.font = [UIFont fontWithName:@"Georgia-Bold" size:34] ?: [UIFont boldSystemFontOfSize:34];
    label.textAlignment = NSTextAlignmentCenter;
    label.shadowColor = [UIColor blackColor];
    label.shadowOffset = CGSizeMake(0, 2);
    label.numberOfLines = 2;
    return label;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor blackColor];
    _selected = -1;

    _rocColor = [self artNamed:@"roc" fallbackColors:@[
        [UIColor colorWithRed:0.16 green:0.22 blue:0.08 alpha:1.0],
        [UIColor colorWithRed:0.02 green:0.03 blue:0.01 alpha:1.0]]];
    _tftColor = [self artNamed:@"tft" fallbackColors:@[
        [UIColor colorWithRed:0.10 green:0.16 blue:0.28 alpha:1.0],
        [UIColor colorWithRed:0.01 green:0.02 blue:0.05 alpha:1.0]]];
    _rocGray = [self desaturated:_rocColor];
    _tftGray = [self desaturated:_tftColor];

    _rocView = [[UIImageView alloc] initWithImage:_rocGray];
    _tftView = [[UIImageView alloc] initWithImage:_tftGray];
    for (UIImageView *view in @[ _rocView, _tftView ]) {
        view.contentMode = UIViewContentModeScaleAspectFill;
        view.clipsToBounds = YES;
        [self.view addSubview:view];
    }
    _rocMask = [CAShapeLayer layer];
    _tftMask = [CAShapeLayer layer];
    _rocView.layer.mask = _rocMask;
    _tftView.layer.mask = _tftMask;
    /* The jagged seam itself, stroked in the selected edition's color:
     * gold for Reign of Chaos, ice blue for The Frozen Throne. */
    _seamLayer = [CAShapeLayer layer];
    _seamLayer.fillColor = nil;
    _seamLayer.lineWidth = 2.5;
    _seamLayer.strokeColor = [UIColor colorWithRed:0.96 green:0.72 blue:0.16 alpha:1.0].CGColor;
    [self.view.layer addSublayer:_seamLayer];

    _rocTitle = [self titleLabel:@"REIGN\nOF CHAOS"];
    _tftTitle = [self titleLabel:@"THE FROZEN\nTHRONE"];
    _rocTitle.hidden = YES;
    _tftTitle.hidden = YES;

    _hintLabel = [[UILabel alloc] init];
    _hintLabel.textColor = [UIColor colorWithRed:0.96 green:0.72 blue:0.16 alpha:1.0];
    _hintLabel.font = [UIFont systemFontOfSize:15 weight:UIFontWeightMedium];
    _hintLabel.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.55];
    _hintLabel.textAlignment = NSTextAlignmentCenter;
    _hintLabel.shadowColor = [UIColor blackColor];
    _hintLabel.shadowOffset = CGSizeMake(0, 1);
    [self.view addSubview:_hintLabel];

    _settingsButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [_settingsButton setTitle:@"⚙" forState:UIControlStateNormal];
    _settingsButton.titleLabel.font = [UIFont systemFontOfSize:30];
    [_settingsButton setTitleColor:[UIColor colorWithWhite:1.0 alpha:0.9] forState:UIControlStateNormal];
    _settingsButton.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.35];
    _settingsButton.layer.cornerRadius = 24;
    [_settingsButton addTarget:self action:@selector(toggleSettings) forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:_settingsButton];

    [self buildSettingsPanel];

    UITapGestureRecognizer *tap = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(handleTap:)];
    [self.view addGestureRecognizer:tap];

    NSNumber *remembered = [[NSUserDefaults standardUserDefaults] objectForKey:@"OWWLauncherEditionTFT"];
    if (remembered) [self selectEdition:remembered.boolValue ? 1 : 0];
    [self refreshState];
    if (![self rocReady]) [self setSettingsOpen:YES animated:NO];
}

- (void)buildSettingsPanel {
    _settingsPanel = [[UIView alloc] init];
    _settingsPanel.backgroundColor = [UIColor colorWithRed:0.07 green:0.07 blue:0.09 alpha:0.96];
    _settingsPanel.layer.cornerRadius = 18;
    _settingsPanel.layer.borderColor = [UIColor colorWithRed:0.55 green:0.44 blue:0.22 alpha:1.0].CGColor;
    _settingsPanel.layer.borderWidth = 1.0;
    _settingsPanel.hidden = YES;
    [self.view addSubview:_settingsPanel];

    UILabel *title = [[UILabel alloc] init];
    title.text = @"Game Files";
    title.textColor = [UIColor colorWithRed:1.0 green:0.84 blue:0.35 alpha:1.0];
    title.font = [UIFont fontWithName:@"Georgia-Bold" size:22] ?: [UIFont boldSystemFontOfSize:22];
    title.tag = 1;
    [_settingsPanel addSubview:title];

    _statusLabel = [[UILabel alloc] init];
    _statusLabel.textColor = [UIColor colorWithWhite:0.92 alpha:1.0];
    _statusLabel.font = [UIFont monospacedSystemFontOfSize:15 weight:UIFontWeightRegular];
    _statusLabel.numberOfLines = 0;
    [_settingsPanel addSubview:_statusLabel];

    UILabel *note = [[UILabel alloc] init];
    note.text = @"Open Work Work plays from your own Warcraft III 1.29.2 Legacy files. "
                @"Download them once with the Battle.net app on a computer, bring the four "
                @"MPQ files plus the Maps and Movies folders to this iPad (AirDrop, "
                @"iCloud Drive, USB), then import them here. You can pick the whole "
                @"Warcraft III (Legacy) folder at once.";
    note.textColor = [UIColor colorWithWhite:0.75 alpha:1.0];
    note.font = [UIFont systemFontOfSize:14];
    note.numberOfLines = 0;
    note.tag = 2;
    [_settingsPanel addSubview:note];

    UIButton *importButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [importButton setTitle:@"Import Game Files…" forState:UIControlStateNormal];
    importButton.titleLabel.font = [UIFont boldSystemFontOfSize:17];
    [importButton setTitleColor:[UIColor blackColor] forState:UIControlStateNormal];
    importButton.backgroundColor = [UIColor colorWithRed:0.85 green:0.68 blue:0.32 alpha:1.0];
    importButton.layer.cornerRadius = 10;
    importButton.tag = 3;
    [importButton addTarget:self action:@selector(importFiles) forControlEvents:UIControlEventTouchUpInside];
    [_settingsPanel addSubview:importButton];

    UIButton *closeButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [closeButton setTitle:@"Close" forState:UIControlStateNormal];
    closeButton.titleLabel.font = [UIFont systemFontOfSize:16];
    [closeButton setTitleColor:[UIColor colorWithWhite:0.9 alpha:1.0] forState:UIControlStateNormal];
    closeButton.tag = 4;
    [closeButton addTarget:self action:@selector(toggleSettings) forControlEvents:UIControlEventTouchUpInside];
    [_settingsPanel addSubview:closeButton];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    CGRect bounds = self.view.bounds;
    CGFloat bw = bounds.size.width, bh = bounds.size.height;
    /* Half faces peeking in from the edges: each portrait is scaled up and
     * pushed outward so only a little more than half the profile shows,
     * nose near the screen edge. Frames keep each image's own aspect. */
    CGFloat rocH = bh * 1.10, rocW = rocH * (1280.0 / 720.0);
    _rocView.frame = CGRectMake(-bw * 0.395, -bh * 0.05, rocW, rocH);
    CGFloat tftW = bw * 1.13, tftH = tftW / (1600.0 / 1200.0);
    _tftView.frame = CGRectMake(bw * 0.185, -bh * 0.11, tftW, tftH);
    _rocView.contentMode = UIViewContentModeScaleToFill;
    _tftView.contentMode = UIViewContentModeScaleToFill;

    /* Jagged diagonal split: the seam runs from upper-middle to
     * lower-middle with a few teeth, RoC on the left, TfT on the right. */
    CGFloat w = bounds.size.width, h = bounds.size.height;
    CGFloat topX = w * 0.56, bottomX = w * 0.44;
    NSMutableArray<NSValue *> *seam = [NSMutableArray array];
    NSInteger teeth = 7;
    for (NSInteger i = 0; i <= teeth; i++) {
        CGFloat t = (CGFloat)i / (CGFloat)teeth;
        CGFloat x = topX + (bottomX - topX) * t + ((i % 2) ? w * 0.012 : -w * 0.012);
        [seam addObject:[NSValue valueWithCGPoint:CGPointMake(x, h * t)]];
    }
    UIBezierPath *rocPath = [UIBezierPath bezierPath];
    [rocPath moveToPoint:CGPointZero];
    for (NSValue *point in seam) [rocPath addLineToPoint:point.CGPointValue];
    [rocPath addLineToPoint:CGPointMake(0, h)];
    [rocPath closePath];
    _rocMask.path = rocPath.CGPath;

    UIBezierPath *tftPath = [UIBezierPath bezierPath];
    [tftPath moveToPoint:CGPointMake(w, 0)];
    [tftPath addLineToPoint:CGPointMake(w, h)];
    for (NSValue *point in [seam reverseObjectEnumerator]) [tftPath addLineToPoint:point.CGPointValue];
    [tftPath closePath];
    _tftMask.path = tftPath.CGPath;
    /* Masks live in each image view's coordinates; the views are shifted
     * outward, so shift the masks back onto the screen. */
    _rocMask.frame = CGRectMake(-_rocView.frame.origin.x, -_rocView.frame.origin.y, w, h);
    _tftMask.frame = CGRectMake(-_tftView.frame.origin.x, -_tftView.frame.origin.y, w, h);
    UIBezierPath *seamPath = [UIBezierPath bezierPath];
    BOOL first = YES;
    for (NSValue *point in seam) {
        if (first) { [seamPath moveToPoint:point.CGPointValue]; first = NO; }
        else [seamPath addLineToPoint:point.CGPointValue];
    }
    _seamLayer.path = seamPath.CGPath;
    _seamLayer.frame = bounds;

    _rocTitle.frame = CGRectMake(w * 0.03, h - 150, w * 0.40, 90);
    _tftTitle.frame = CGRectMake(w * 0.57, h - 150, w * 0.40, 90);
    _hintLabel.frame = CGRectMake(0, h - 54, w, 54);
    _settingsButton.frame = CGRectMake(w - 68, 24, 48, 48);

    CGFloat panelW = MIN(w * 0.52, 560), panelH = 385;
    CGRect panelFrame = CGRectMake(w - panelW - 20, _settingsOpen ? 84 : 84 - panelH - 40, panelW, panelH);
    _settingsPanel.frame = panelFrame;
    [_settingsPanel viewWithTag:1].frame = CGRectMake(24, 18, panelW - 48, 30);
    _statusLabel.frame = CGRectMake(24, 54, panelW - 48, 108);
    [_settingsPanel viewWithTag:2].frame = CGRectMake(24, 166, panelW - 48, 92);
    [_settingsPanel viewWithTag:3].frame = CGRectMake(24, panelH - 112, panelW - 48, 48);
    [_settingsPanel viewWithTag:4].frame = CGRectMake(24, panelH - 56, panelW - 48, 40);
}

- (void)refreshState {
    NSMutableString *status = [NSMutableString string];
    for (NSString *name in OWWArchiveNames()) {
        [status appendFormat:@"%@  %@\n", [self archivePresent:name] ? @"✓" : @"✗", name];
    }
    _statusLabel.text = status;

    BOOL roc = [self rocReady], tft = [self tftReady];
    _rocTitle.alpha = roc ? 1.0 : 0.45;
    _tftTitle.alpha = tft ? 1.0 : 0.45;
    if (_selected == 0 && !roc) _selected = -1;
    if (_selected == 1 && !tft) _selected = -1;
    UIImage *rocImage = (_selected == 0) ? _rocColor : _rocGray;
    UIImage *tftImage = (_selected == 1) ? _tftColor : _tftGray;
    if (_rocView.image != rocImage)
        [UIView transitionWithView:_rocView duration:0.45 options:UIViewAnimationOptionTransitionCrossDissolve
                        animations:^{ self->_rocView.image = rocImage; } completion:nil];
    if (_tftView.image != tftImage)
        [UIView transitionWithView:_tftView duration:0.45 options:UIViewAnimationOptionTransitionCrossDissolve
                        animations:^{ self->_tftView.image = tftImage; } completion:nil];
    UIColor *seamColor = (_selected == 1)
        ? [UIColor colorWithRed:0.25 green:0.75 blue:0.95 alpha:1.0]
        : [UIColor colorWithRed:0.96 green:0.72 blue:0.16 alpha:1.0];
    CABasicAnimation *seamAnim = [CABasicAnimation animationWithKeyPath:@"strokeColor"];
    seamAnim.fromValue = (id)_seamLayer.strokeColor;
    seamAnim.toValue = (id)seamColor.CGColor;
    seamAnim.duration = 0.45;
    [_seamLayer addAnimation:seamAnim forKey:@"strokeColor"];
    _seamLayer.strokeColor = seamColor.CGColor;

    if (!roc) {
        _hintLabel.text = @"Import your Warcraft III 1.29.2 files to play";
    } else if (_selected == 0) {
        _hintLabel.text = @"REIGN OF CHAOS selected \u2014 Tap again to launch!";
    } else if (_selected == 1) {
        _hintLabel.text = @"THE FROZEN THRONE selected \u2014 Tap again to launch!";
    } else {
        _hintLabel.text = @"Tap an edition";
    }
}

- (void)selectEdition:(NSInteger)edition {
    if (edition == 0 && ![self rocReady]) return;
    if (edition == 1 && ![self tftReady]) return;
    _selected = edition;
    [self refreshState];
}

- (void)handleTap:(UITapGestureRecognizer *)tap {
    if (_settingsOpen) return;
    CGPoint point = [tap locationInView:self.view];
    CGFloat w = self.view.bounds.size.width, h = self.view.bounds.size.height;
    CGFloat seamX = w * (0.56 + (0.44 - 0.56) * (point.y / h));
    NSInteger edition = (point.x < seamX) ? 0 : 1;
    if (edition == 0 && ![self rocReady]) { [self setSettingsOpen:YES animated:YES]; return; }
    if (edition == 1 && ![self tftReady]) { [self setSettingsOpen:YES animated:YES]; return; }
    if (_selected == edition) {
        self.editionTFT = (edition == 1);
        [[NSUserDefaults standardUserDefaults] setBool:self.editionTFT forKey:@"OWWLauncherEditionTFT"];
        self.done = YES;
    } else {
        [self selectEdition:edition];
    }
}

- (void)setSettingsOpen:(BOOL)open animated:(BOOL)animated {
    _settingsOpen = open;
    if (open) _settingsPanel.hidden = NO;
    [self refreshState];
    void (^changes)(void) = ^{ [self.view setNeedsLayout]; [self.view layoutIfNeeded]; };
    if (animated) {
        [UIView animateWithDuration:0.35 delay:0 usingSpringWithDamping:0.85 initialSpringVelocity:0
                            options:UIViewAnimationOptionCurveEaseOut animations:changes
                         completion:^(BOOL finished) { if (!open) self->_settingsPanel.hidden = YES; }];
    } else {
        changes();
        if (!open) _settingsPanel.hidden = YES;
    }
}

- (void)toggleSettings {
    [self setSettingsOpen:!_settingsOpen animated:YES];
}

- (void)importFiles {
    UIDocumentPickerViewController *picker =
        [[UIDocumentPickerViewController alloc]
            initForOpeningContentTypes:@[ UTTypeData, UTTypeFolder ] asCopy:YES];
    picker.delegate = self;
    picker.allowsMultipleSelection = YES;
    [self presentViewController:picker animated:YES completion:nil];
}

- (void)importItemAtPath:(NSString *)path {
    NSFileManager *fm = [NSFileManager defaultManager];
    BOOL isDir = NO;
    if (![fm fileExistsAtPath:path isDirectory:&isDir]) return;
    NSString *name = path.lastPathComponent;
    if (isDir) {
        if ([name caseInsensitiveCompare:@"Maps"] == NSOrderedSame ||
            [name caseInsensitiveCompare:@"Movies"] == NSOrderedSame) {
            NSString *canonical = [name capitalizedString];
            NSString *dest = [self.documentsDir stringByAppendingPathComponent:canonical];
            [fm createDirectoryAtPath:dest withIntermediateDirectories:YES attributes:nil error:nil];
            for (NSString *entry in [fm contentsOfDirectoryAtPath:path error:nil]) {
                NSString *from = [path stringByAppendingPathComponent:entry];
                NSString *to = [dest stringByAppendingPathComponent:entry];
                BOOL entryIsDir = NO;
                [fm fileExistsAtPath:from isDirectory:&entryIsDir];
                if (entryIsDir) {
                    /* One level of subfolders (Maps\\FrozenThrone and friends). */
                    [fm createDirectoryAtPath:to withIntermediateDirectories:YES attributes:nil error:nil];
                    for (NSString *sub in [fm contentsOfDirectoryAtPath:from error:nil]) {
                        [fm removeItemAtPath:[to stringByAppendingPathComponent:sub] error:nil];
                        [fm copyItemAtPath:[from stringByAppendingPathComponent:sub]
                                    toPath:[to stringByAppendingPathComponent:sub] error:nil];
                    }
                } else {
                    [fm removeItemAtPath:to error:nil];
                    [fm copyItemAtPath:from toPath:to error:nil];
                }
            }
            return;
        }
        /* Any other folder (the whole Legacy install, say): take what the
         * game needs out of it and ignore the rest. */
        for (NSString *entry in [fm contentsOfDirectoryAtPath:path error:nil]) {
            [self importItemAtPath:[path stringByAppendingPathComponent:entry]];
        }
        return;
    }
    for (NSString *archive in OWWArchiveNames()) {
        if ([name caseInsensitiveCompare:archive] == NSOrderedSame) {
            NSString *dest = [self.documentsDir stringByAppendingPathComponent:archive];
            [fm removeItemAtPath:dest error:nil];
            NSError *error = nil;
            if (![fm copyItemAtPath:path toPath:dest error:&error]) {
                NSLog(@"OWWLauncher: import of %@ failed: %@", archive, error);
            }
            return;
        }
    }
}

- (void)documentPicker:(UIDocumentPickerViewController *)controller
    didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    for (NSURL *url in urls) [self importItemAtPath:url.path];
    [self refreshState];
    if ([self rocReady] && _selected < 0) [self selectEdition:[self tftReady] ? 1 : 0];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
    return UIInterfaceOrientationMaskLandscape;
}

- (BOOL)prefersStatusBarHidden {
    return YES;
}

@end

void OWWTouchOverlayInstall(void);

/* Render scale the iOS way: shrink the GL view's contentScaleFactor so the
 * drawable itself is smaller and iOS upscales it. No offscreen target. */
void OWWSetRenderScale(int percent, int sharpen) {
    if (percent < 50) percent = 50;
    if (percent > 100) percent = 100;
    dispatch_async(dispatch_get_main_queue(), ^{
        for (UIScene *scene in [UIApplication sharedApplication].connectedScenes) {
            if (![scene isKindOfClass:[UIWindowScene class]]) continue;
            for (UIWindow *window in ((UIWindowScene *)scene).windows) {
                NSMutableArray<UIView *> *stack = [NSMutableArray arrayWithObject:window];
                while (stack.count) {
                    UIView *view = stack.lastObject;
                    [stack removeLastObject];
                    if ([view.layer isKindOfClass:[CAEAGLLayer class]]) {
                        CGFloat native = [UIScreen mainScreen].nativeScale;
                        view.contentScaleFactor = native * percent / 100.0;
                        view.layer.magnificationFilter = sharpen > 0 ? kCAFilterNearest : kCAFilterLinear;
                        [view setNeedsLayout];
                        return;
                    }
                    [stack addObjectsFromArray:view.subviews];
                }
            }
        }
    });
}

int OWW_iOSLauncherRun(const char *documents_dir, int *edition_tft) {
    @autoreleasepool {
        UIWindowScene *scene = nil;
        for (UIScene *candidate in [UIApplication sharedApplication].connectedScenes) {
            if ([candidate isKindOfClass:[UIWindowScene class]]) { scene = (UIWindowScene *)candidate; break; }
        }
        OWWLauncherViewController *controller = [[OWWLauncherViewController alloc] init];
        controller.documentsDir = [NSString stringWithUTF8String:documents_dir];
        UIWindow *window = scene ? [[UIWindow alloc] initWithWindowScene:scene]
                                  : [[UIWindow alloc] initWithFrame:[UIScreen mainScreen].bounds];
        window.rootViewController = controller;
        window.windowLevel = UIWindowLevelNormal + 1;
        [window makeKeyAndVisible];

        while (!controller.done) {
            [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                                     beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        }
        if (edition_tft) *edition_tft = controller.editionTFT ? 1 : 0;
        window.hidden = YES;
        window.rootViewController = nil;
        OWWTouchOverlayInstall();
        return 1;
    }
}

/* ---- Touch overlay: control groups + home, RA2-style ------------------
 * Elegant UIKit buttons over the game, not engine-drawn pixels: a wooden
 * home button with the house carved into it, a I-IX chip that expands
 * into roman-numeral group buttons in a Warcraft-ish serif, counts as
 * small badges. The window passes touches through everywhere else. */
extern void CL_TouchGroupTap(int group);
extern void CL_TouchGroupAssign(int group);
extern void CL_TouchHomeTap(void);
extern void CL_TouchTabTap(void);
extern int CL_TouchGroupCount(int group);
extern bool CL_TouchOverlayVisible(void);

@interface OWWOverlayWindow : UIWindow
@end
@implementation OWWOverlayWindow
- (UIView *)hitTest:(CGPoint)point withEvent:(UIEvent *)event {
    UIView *hit = [super hitTest:point withEvent:event];
    return (hit == self || hit == self.rootViewController.view) ? nil : hit;
}
@end

@interface OWWOverlayController : UIViewController
@property (nonatomic, strong) UIButton *homeButton;
@property (nonatomic, strong) UIButton *tabButton;
@property (nonatomic, strong) UIButton *chipButton;
@property (nonatomic, strong) NSMutableArray<UIButton *> *groupButtons;
@property (nonatomic, strong) NSMutableArray<UILabel *> *badges;
@property (nonatomic) BOOL expanded;
@property (nonatomic) NSInteger selected;
@property (nonatomic, strong) NSTimer *timer;
@property (nonatomic, strong) NSDate *lastInteract;
@end

@implementation OWWOverlayController

- (BOOL)prefersStatusBarHidden { return YES; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
    return UIInterfaceOrientationMaskLandscape;
}

static UIColor *OWWGold(void) { return [UIColor colorWithRed:0.85 green:0.68 blue:0.32 alpha:1.0]; }
static UIFont *OWWSerif(CGFloat size) {
    return [UIFont fontWithName:@"Georgia-Bold" size:size] ?: [UIFont boldSystemFontOfSize:size];
}

- (UIButton *)makeButtonWithTitle:(NSString *)title fontSize:(CGFloat)fontSize {
    UIButton *button = [UIButton buttonWithType:UIButtonTypeCustom];
    [button setTitle:title forState:UIControlStateNormal];
    [button setTitleColor:[UIColor colorWithRed:1.0 green:0.84 blue:0.35 alpha:1.0]
                 forState:UIControlStateNormal];
    button.titleLabel.font = OWWSerif(fontSize);
    button.backgroundColor = [UIColor colorWithRed:0.07 green:0.09 blue:0.16 alpha:0.88];
    button.layer.cornerRadius = 10;
    button.layer.borderColor = [OWWGold() colorWithAlphaComponent:0.75].CGColor;
    button.layer.borderWidth = 1.0;
    button.layer.shadowColor = [UIColor blackColor].CGColor;
    button.layer.shadowOpacity = 0.45;
    button.layer.shadowRadius = 4;
    button.layer.shadowOffset = CGSizeMake(0, 2);
    return button;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor clearColor];
    self.selected = 0;
    self.lastInteract = [NSDate date];

    /* Home: house carved into wood. */
    self.homeButton = [self makeButtonWithTitle:@"" fontSize:20];
    UIImage *house = [UIImage systemImageNamed:@"house.fill"];
    [self.homeButton setImage:house forState:UIControlStateNormal];
    self.homeButton.tintColor = [UIColor colorWithRed:1.0 green:0.84 blue:0.35 alpha:1.0];
    self.homeButton.imageView.layer.shadowColor = [UIColor blackColor].CGColor;
    self.homeButton.imageView.layer.shadowOpacity = 1.0;
    self.homeButton.imageView.layer.shadowRadius = 0;
    self.homeButton.imageView.layer.shadowOffset = CGSizeMake(0, 1.2);
    [self.homeButton addTarget:self action:@selector(homeTapped)
              forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:self.homeButton];

    self.tabButton = [self makeButtonWithTitle:@"Tab" fontSize:13];
    [self.tabButton addTarget:self action:@selector(tabTapped)
              forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:self.tabButton];

    self.chipButton = [self makeButtonWithTitle:@"I–VI" fontSize:11];
    [self.chipButton addTarget:self action:@selector(chipTapped)
              forControlEvents:UIControlEventTouchUpInside];
    UILongPressGestureRecognizer *chipHold = [[UILongPressGestureRecognizer alloc]
        initWithTarget:self action:@selector(chipHeld:)];
    chipHold.minimumPressDuration = 0.45;
    [self.chipButton addGestureRecognizer:chipHold];
    [self.view addSubview:self.chipButton];

    NSArray<NSString *> *roman = @[@"I", @"II", @"III", @"IV", @"V",
                                   @"VI", @"VII", @"VIII", @"IX"];
    self.groupButtons = [NSMutableArray array];
    self.badges = [NSMutableArray array];
    for (NSInteger i = 0; i < 6; i++) {
        UIButton *button = [self makeButtonWithTitle:roman[i] fontSize:15];
        button.tag = i + 1;
        button.alpha = 0;
        [button addTarget:self action:@selector(groupTapped:)
         forControlEvents:UIControlEventTouchUpInside];
        UILongPressGestureRecognizer *hold = [[UILongPressGestureRecognizer alloc]
            initWithTarget:self action:@selector(groupHeld:)];
        hold.minimumPressDuration = 0.45;
        [button addGestureRecognizer:hold];
        UILabel *badge = [[UILabel alloc] init];
        badge.font = [UIFont boldSystemFontOfSize:11];
        badge.textColor = [UIColor blackColor];
        badge.backgroundColor = OWWGold();
        badge.textAlignment = NSTextAlignmentCenter;
        badge.layer.cornerRadius = 7;
        badge.layer.masksToBounds = YES;
        badge.hidden = YES;
        [button addSubview:badge];
        [self.badges addObject:badge];
        [self.groupButtons addObject:button];
        [self.view addSubview:button];
    }
    self.timer = [NSTimer scheduledTimerWithTimeInterval:0.15 target:self
                                                selector:@selector(refresh)
                                                userInfo:nil repeats:YES];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    CGFloat h = self.view.bounds.size.height;
    CGFloat size = 36, x = 8;
    CGFloat chipY = h * 0.30;
    self.homeButton.frame = CGRectMake(x, chipY - 2 * (size + 8), size, size);
    self.tabButton.frame = CGRectMake(x, chipY - size - 8, size, size);
    self.chipButton.frame = CGRectMake(x, chipY, size, size);
    /* home shares the slate-and-gold style of the group buttons */
    CGFloat buttonH = 30;
    for (NSInteger i = 0; i < 6; i++) {
        UIButton *button = self.groupButtons[i];
        CGFloat y = chipY + size + 8 + (self.expanded ? i * (buttonH + 5) : 0);
        BOOL keepVisible = !self.expanded && self.selected == i + 1;
        button.frame = CGRectMake(x, self.expanded || keepVisible ? y : chipY + size + 8,
                                  size, buttonH);
        if (!self.expanded) button.alpha = keepVisible ? 1.0 : 0.0;
        UILabel *badge = self.badges[i];
        badge.frame = CGRectMake(size - 20, buttonH - 15, 18, 13);
    }
}

- (void)setExpanded:(BOOL)expanded {
    _expanded = expanded;
    self.lastInteract = [NSDate date];
    [UIView animateWithDuration:0.28 delay:0
                        options:UIViewAnimationOptionCurveEaseOut
                     animations:^{
        [self viewDidLayoutSubviews];
        for (UIButton *button in self.groupButtons)
            button.alpha = (expanded || button.tag == self.selected) ? 1.0 : 0.0;
    } completion:nil];
}

- (void)homeTapped { CL_TouchHomeTap(); }
- (void)tabTapped { CL_TouchTabTap(); }
- (void)chipTapped { [self setExpanded:!self.expanded]; }
- (void)chipHeld:(UILongPressGestureRecognizer *)gesture {
    if (gesture.state == UIGestureRecognizerStateBegan && self.selected >= 1) {
        CL_TouchGroupAssign((int)self.selected);
        [self refresh];
    }
}
- (void)groupTapped:(UIButton *)button {
    self.selected = button.tag;
    self.lastInteract = [NSDate date];
    CL_TouchGroupTap((int)button.tag);
    [self refresh];
}
- (void)groupHeld:(UILongPressGestureRecognizer *)gesture {
    if (gesture.state == UIGestureRecognizerStateBegan) {
        self.selected = gesture.view.tag;
        self.lastInteract = [NSDate date];
        CL_TouchGroupAssign((int)gesture.view.tag);
        [self refresh];
    }
}

- (void)refresh {
    BOOL visible = CL_TouchOverlayVisible();
    self.view.hidden = !visible;
    if (!visible) return;
    if (self.expanded && [[NSDate date] timeIntervalSinceDate:self.lastInteract] > 4.0)
        [self setExpanded:NO];
    NSArray<NSString *> *roman = @[@"", @"I", @"II", @"III", @"IV", @"V",
                                   @"VI", @"VII", @"VIII", @"IX"];
    [self.chipButton setTitle:@"I–VI" forState:UIControlStateNormal];
    (void)roman;
    for (NSInteger i = 0; i < 6; i++) {
        int count = CL_TouchGroupCount((int)i + 1);
        UIButton *button = self.groupButtons[i];
        UILabel *badge = self.badges[i];
        badge.hidden = count == 0;
        badge.text = [NSString stringWithFormat:@"%d", count];
        BOOL isSelected = self.selected == i + 1;
        button.layer.borderColor = [(isSelected ? [UIColor colorWithRed:1.0 green:0.85 blue:0.45 alpha:1]
                                                 : [OWWGold() colorWithAlphaComponent:0.75]) CGColor];
        button.layer.borderWidth = isSelected ? 2.0 : 1.0;
        [button setTitleColor:(count == 0
            ? [UIColor colorWithRed:1.0 green:0.84 blue:0.35 alpha:0.38]
            : [UIColor colorWithRed:1.0 green:0.84 blue:0.35 alpha:1.0])
                     forState:UIControlStateNormal];
    }
}
@end

static UIWindow *OWWOverlayWindowInstance;
void OWWTouchOverlayInstall(void) {
    if (OWWOverlayWindowInstance) return;
    UIWindowScene *scene = nil;
    for (UIScene *candidate in [UIApplication sharedApplication].connectedScenes) {
        if ([candidate isKindOfClass:[UIWindowScene class]]) {
            scene = (UIWindowScene *)candidate;
            break;
        }
    }
    OWWOverlayWindow *window = scene
        ? [[OWWOverlayWindow alloc] initWithWindowScene:scene]
        : [[OWWOverlayWindow alloc] initWithFrame:[UIScreen mainScreen].bounds];
    window.windowLevel = UIWindowLevelNormal + 2;
    window.backgroundColor = [UIColor clearColor];
    window.rootViewController = [[OWWOverlayController alloc] init];
    window.hidden = NO;
    OWWOverlayWindowInstance = window;
}

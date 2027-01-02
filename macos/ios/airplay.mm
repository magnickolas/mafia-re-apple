// The game on an AirPlay or cabled display (iPhone and iPad). Adapted from Liberty Pro Max
// (src/airplay_ios.mm at 8b8ace7). Info.plist
// declares the external display scene role, so iOS gives that display to
// MafiaAirPlayDelegate as a screen of its own instead of a mirror of the
// device. Once the game runs, its SDL window is moved into that scene: the
// Metal device sizes its drawable from the window every frame
// (SDL_GetWindowSizeInPixels, which follows the window's screen), so the
// game draws at the display's size, with the back buffer's aspect kept.
// The device meanwhile shows a black "Playing on AirPlay" cover that takes
// the touches: on the display the game is played with a controller, a
// keyboard or the MIDI mouse. When the display goes, the window comes back.
// Before the game's window exists the display shows the app's name.

#import <UIKit/UIKit.h>
#import <objc/runtime.h>

#include <SDL3/SDL.h>
#include "ios.h"
#include "touch.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace {

// A trace of what iOS does with scenes, in Library/Caches/airplay.txt (written
// directly: some of it happens before the game's log is open).
void Trace(NSString* fmt, ...) NS_FORMAT_FUNCTION(1, 2);
void Trace(NSString* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  NSString* line = [[NSString alloc] initWithFormat:fmt arguments:ap];
  va_end(ap);
  std::fprintf(stderr, "airplay: %s\n", line.UTF8String);
  NSString* path = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject
      stringByAppendingPathComponent:@"airplay.txt"];
  NSString* stamped = [NSString stringWithFormat:@"%@ %@\n", NSDate.date, line];
  NSFileHandle* h = [NSFileHandle fileHandleForWritingAtPath:path];
  if (!h) {
    [stamped writeToFile:path atomically:NO encoding:NSUTF8StringEncoding error:nil];
    return;
  }
  [h seekToEndOfFile];
  [h writeData:[stamped dataUsingEncoding:NSUTF8StringEncoding]];
  [h closeFile];
}

}  // namespace

void mafia::ios::trace(const char* line) { Trace(@"%s", line); }

namespace {

UIWindowScene* g_external = nil;   // the display's scene, while connected
UIWindow* g_placeholder = nil;     // on the display before the game
UIWindow* g_cover = nil;           // on the device: behind the game, or the cover
UILabel* g_cover_label = nil;
UIView* g_ground = nil;            // its background, which is never redrawn
UIView* g_controller = nil;        // on the cover: the touch controls as a full-screen controller
UIWindowScene* g_home = nil;       // the game window's own scene
bool g_started = false;            // startAirPlay has run
bool g_away = false;               // the game window is on the display
int g_width = 0, g_height = 0;     // the picture that fills the display the game is on
bool g_connecting = false;         // inside the display scene's willConnect
NSTimer* g_retry = nil;
struct Shown { double last = 0, worst = 0; unsigned frames = 0, late = 0; };
Shown g_shown;
std::mutex g_shown_mutex;

UIWindow* GameWindow() {
  if (!(SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO)) return nil;
  int n = 0;
  SDL_Window** windows = SDL_GetWindows(&n);
  UIWindow* w = nil;
  if (windows && n > 0)
    w = (__bridge UIWindow*)SDL_GetPointerProperty(SDL_GetWindowProperties(windows[0]),
                                                   SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
  SDL_free(windows);
  return w;
}

// The views under `v` drawn at `scale` (SDL's Metal view keeps the scale
// of the screen it was made on).
void SetScale(UIView* v, CGFloat scale) {
  v.contentScaleFactor = scale;
  v.layer.contentsScale = scale;
  for (UIView* s in v.subviews) SetScale(s, scale);
  [v setNeedsLayout];
}

UILabel* Label(NSString* text, CGRect frame) {
  UILabel* l = [[UILabel alloc] initWithFrame:frame];
  l.text = text;
  l.textColor = UIColor.whiteColor;
  l.textAlignment = NSTextAlignmentCenter;
  l.font = [UIFont systemFontOfSize:22 weight:UIFontWeightSemibold];
  l.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  return l;
}

UIWindow* BlackWindow(UIWindowScene* scene, NSString* text) {
  UIWindow* w = [[UIWindow alloc] initWithWindowScene:scene];
  UIViewController* vc = [UIViewController new];
  vc.view.backgroundColor = UIColor.blackColor;
  [vc.view addSubview:Label(text, vc.view.bounds)];
  w.rootViewController = vc;
  return w;
}

// The device's own window, made once with the game's: its view controller
// registers the display (iOS 27 connects the display's scene only to an
// app that registers a scene accessory from a view controller on screen,
// and the game's own moves to the display). Behind the game, clear and
// letting touches through; while the game is away, a black cover with a
// label in front, taking them.
void ShowCover(bool on) {
  if (!g_cover) return;
  g_cover.windowLevel = on ? UIWindowLevelAlert + 1 : UIWindowLevelNormal - 1;
  g_cover.userInteractionEnabled = on;
  g_cover.rootViewController.view.backgroundColor = on ? UIColor.blackColor : UIColor.clearColor;
  g_cover_label.hidden = !on;
  if (!on) g_controller.hidden = g_ground.hidden = YES;
}

void MakeCover(UIWindowScene* scene) {
  if (g_cover || !scene) return;
  g_cover = [[UIWindow alloc] initWithWindowScene:scene];
  UIViewController* vc = [NSClassFromString(@"MafiaPhoneController") new];
  g_cover_label = Label(@"Playing on AirPlay", vc.view.bounds);
  [vc.view addSubview:g_cover_label];
  g_ground = [[NSClassFromString(@"MafiaGroundView") alloc] initWithFrame:vc.view.bounds];
  g_ground.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  g_ground.userInteractionEnabled = NO;
  g_ground.hidden = YES;
  [vc.view addSubview:g_ground];
  g_controller = [[NSClassFromString(@"MafiaTouchView") alloc] initWithFrame:vc.view.bounds];
  g_controller.opaque = NO;
  g_controller.backgroundColor = UIColor.clearColor;
  // The game waits while this view is drawn: two pixels a point, as over the game, and rasterised on another thread
  g_controller.contentScaleFactor = 2;
  g_controller.layer.drawsAsynchronously = YES;
  g_controller.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  g_controller.multipleTouchEnabled = YES;
  g_controller.hidden = YES;
  [vc.view addSubview:g_controller];
  g_cover.rootViewController = vc;
  ShowCover(false);
  g_cover.hidden = NO;  // not key: the game's window keeps the keyboard and controllers
}

// UIKit asserts when a window moves to a scene it is taking down, as when iOS closes the app during AirPlay.
bool Usable(UIWindowScene* scene) {
  return scene && scene.activationState != UISceneActivationStateUnattached &&
         [UIApplication.sharedApplication.connectedScenes containsObject:scene];
}

// The settings' number of pixels in the display's shape, so that it costs the GPU the same
void FitPicture() {
  const auto o = mafia::ios::options();
  g_width = o.width;
  g_height = o.height;
  if (!g_away) return;
  const CGSize s = g_external.coordinateSpace.bounds.size;
  const double scale = g_external.screen.scale, w = s.width * scale, h = s.height * scale;
  if (w < 1 || h < 1) return;
  const double high = std::min({std::sqrt(double(o.width) * o.height * h / w), h, 4096 * h / w});
  g_height = std::max(int(std::lround(high / 2)) * 2, 480);
  g_width = std::clamp(int(std::lround(g_height * w / h / 2)) * 2, 640, 4096);
  Trace(@"picture %dx%d", g_width, g_height);
}

void ToDisplay(UIWindow* game) {
  // A scene still connecting counts as unattached too, but takes the window
  if (!g_connecting && !Usable(g_external)) {
    Trace(@"external display not ready (state %ld)", (long)g_external.activationState);
    return;
  }
  g_home = game.windowScene;
  [g_placeholder setHidden:YES];
  g_placeholder = nil;
  game.windowScene = g_external;
  game.frame = g_external.coordinateSpace.bounds;
  SetScale(game, g_external.screen.scale);
  [game makeKeyAndVisible];
  g_away = true;
  FitPicture();
  ShowCover(true);
  const CGSize s = g_external.coordinateSpace.bounds.size;
  NSMutableArray* modes = [NSMutableArray array];
  for (UIScreenMode* m in g_external.screen.availableModes)
    [modes addObject:[NSString stringWithFormat:@"%.0fx%.0f", m.size.width, m.size.height]];
  Trace(@"game on the external display, %.0fx%.0f points @%.0fx, up to %ld fps, modes %@", s.width, s.height,
        g_external.screen.scale, (long)g_external.screen.maximumFramesPerSecond, [modes componentsJoinedByString:@" "]);
}

void ToDevice(UIWindow* game) {
  g_away = false;
  FitPicture();
  ShowCover(false);
  if (!game || !Usable(g_home)) {
    Trace(@"game window lost with the display (window %@, home scene %@)", game, g_home);
    return;
  }
  game.windowScene = g_home;
  game.frame = g_home.coordinateSpace.bounds;
  SetScale(game, g_home.screen.scale);
  [game makeKeyAndVisible];
  Trace(@"game back on the device");
}

// Puts everything where it belongs now (main thread).
void Update() {
  if (!g_started) {
    if (g_external && !g_placeholder) {
      g_placeholder = BlackWindow(g_external, @"Mafia");
      g_placeholder.hidden = NO;
    }
    return;
  }
  UIWindow* game = GameWindow();
  if (game && !g_cover) MakeCover(game.windowScene);
  if (!game) {
    if (g_away) Trace(@"no game window to bring back from the display");
    // The game's window is made a moment after the start: look again.
    if (!g_retry)
      g_retry = [NSTimer scheduledTimerWithTimeInterval:1.0 repeats:YES block:^(NSTimer* t) {
        if (GameWindow()) {
          [t invalidate];
          g_retry = nil;
          Update();
        }
      }];
    return;
  }
  if (g_external && !g_away) {
    ToDisplay(game);
  } else if (!g_external && g_away) {
    ToDevice(game);
  }
}

}  // namespace

@interface MafiaAirPlayDelegate : UIResponder <UIWindowSceneDelegate>
@end

// A dark red ground, like the icon
@interface MafiaGroundView : UIView
@end
@implementation MafiaGroundView
+ (Class)layerClass { return CAGradientLayer.class; }
- (instancetype)initWithFrame:(CGRect)frame {
  if ((self = [super initWithFrame:frame])) {
    CAGradientLayer* g = (CAGradientLayer*)self.layer;
    g.type = kCAGradientLayerRadial;
    g.colors = @[ (id)[UIColor colorWithRed:0.28 green:0.04 blue:0.07 alpha:1].CGColor,
                  (id)[UIColor colorWithRed:0.06 green:0.01 blue:0.02 alpha:1].CGColor ];
    g.startPoint = CGPointMake(0.5, 0.5);
    g.endPoint = CGPointMake(1.1, 1.8);
  }
  return self;
}
@end

// The phone as a controller while the game plays on AirPlay: the touch controls, drawn and touched here (touch.mm)
@interface MafiaTouchView : UIView
@end

@implementation MafiaTouchView
- (void)drawRect:(CGRect)rect {
  CGRect b = self.bounds;
  mafia::touch::draw(UIGraphicsGetCurrentContext(), b.size.width, b.size.height,
                     UIEdgeInsetsInsetRect(b, self.safeAreaInsets), true);
}
- (void)send:(NSSet<UITouch*>*)touches phase:(mafia::touch::Phase)phase {
  CGRect b = self.bounds;
  CGRect safe = UIEdgeInsetsInsetRect(b, self.safeAreaInsets);
  for (UITouch* t in touches) {
    CGPoint p = [t locationInView:self];
    mafia::touch::finger(phase, (uintptr_t)(__bridge void*)t, p.x, p.y, b.size.width, b.size.height, safe);
  }
  // updateController redraws
}
- (void)touchesBegan:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e { [self send:t phase:mafia::touch::down]; }
- (void)touchesMoved:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e { [self send:t phase:mafia::touch::moved]; }
- (void)touchesEnded:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e { [self send:t phase:mafia::touch::up]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e { [self send:t phase:mafia::touch::up]; }
@end

// The device window's view controller (MakeCover): registers the display.
@interface MafiaPhoneController : UIViewController
@end

namespace {
id g_registration = nil;  // UISceneAccessoryRegistration: kept, or the registration ends
BOOL g_available = NO;
}  // namespace

@implementation MafiaPhoneController

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  if (g_registration) return;
  if (@available(iOS 27.0, *)) {
    UISceneConfiguration* c = [[UISceneConfiguration alloc] initWithName:@"AirPlay"
                                                             sessionRole:UIWindowSceneSessionRoleExternalDisplayNonInteractive];
    c.sceneClass = UIWindowScene.class;
    c.delegateClass = MafiaAirPlayDelegate.class;
    UISceneAccessoryRegistration* r =
        [self registerSceneAccessory:[UISceneAccessory externalNonInteractiveSceneAccessoryWithConfiguration:c]];
    r.enabled = YES;
    g_registration = r;
    Trace(@"scene accessory registered (available %d)", r.available);
  } else {
    Trace(@"before iOS 27: the display's scene comes from Info.plist");
  }
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  if (@available(iOS 27.0, *)) {
    UISceneAccessoryRegistration* r = g_registration;
    if (r && r.available != g_available) {
      g_available = r.available;
      Trace(@"scene accessory available: %d", g_available);
    }
  }
}

@end

@implementation MafiaAirPlayDelegate

// SDL's application delegate (SDLUIKitSceneDelegate) answers
// application:configurationForConnectingSceneSession:options: with its
// own scene delegate for every role, which wins over Info.plist: the
// display would go to SDL, which leaves it mirroring. Before
// UIApplicationMain, that answer is changed for the external display's
// role only.
+ (void)load {
  // Before iOS 13 there are no scenes: the display mirrors the device.
  if (@available(iOS 13.0, *)) {} else return;
  // Off in the Settings app: SDL keeps the display, which then mirrors the device.
  id on = [NSUserDefaults.standardUserDefaults objectForKey:@"airplay"];
  if (on && ![on boolValue]) {
    Trace(@"external display: mirroring (off in Settings)");
    return;
  }
  Class sdl = NSClassFromString(@"SDLUIKitSceneDelegate");
  const SEL sel = @selector(application:configurationForConnectingSceneSession:options:);
  Method m = sdl ? class_getInstanceMethod(sdl, sel) : nullptr;
  if (!m) {
    Trace(@"SDL's scene configuration not found (class %@)", sdl);
    return;
  }
  using Config = UISceneConfiguration* (*)(id, SEL, UIApplication*, UISceneSession*, UISceneConnectionOptions*);
  const Config sdl_config = (Config)method_getImplementation(m);
  IMP ours = imp_implementationWithBlock(
      ^UISceneConfiguration*(id self_, UIApplication* app, UISceneSession* session, UISceneConnectionOptions* options) {
        Trace(@"configuration asked for role %@", session.role);
        // iOS 16 and later name the display's role ...NonInteractive; iOS 15 calls it ...ExternalDisplay. As
        // literals, since the newer constant is missing on iOS 15.
        if ([session.role isEqualToString:@"UIWindowSceneSessionRoleExternalDisplayNonInteractive"] ||
            [session.role isEqualToString:@"UIWindowSceneSessionRoleExternalDisplay"]) {
          UISceneConfiguration* c = [[UISceneConfiguration alloc] initWithName:@"AirPlay" sessionRole:session.role];
          c.sceneClass = UIWindowScene.class;
          c.delegateClass = MafiaAirPlayDelegate.class;
          return c;
        }
        return sdl_config(self_, sel, app, session, options);
      });
  method_setImplementation(m, ours);
  Trace(@"scene configuration routed (launch)");
  NSDictionary* manifest = [NSBundle.mainBundle objectForInfoDictionaryKey:@"UIApplicationSceneManifest"];
  Trace(@"Info.plist scene roles: %@, bundle %@",
        [[manifest[@"UISceneConfigurations"] allKeys] componentsJoinedByString:@", "] ?: @"(no manifest)",
        NSBundle.mainBundle.bundleIdentifier);
  // Every scene and screen iOS connects, whoever's delegate it gets.
  [NSNotificationCenter.defaultCenter addObserverForName:UISceneWillConnectNotification object:nil queue:nil
      usingBlock:^(NSNotification* n) {
        UIScene* sc = n.object;
        Trace(@"scene connects: role %@, config %@, delegate %@", sc.session.role,
              sc.session.configuration.name, NSStringFromClass(sc.session.configuration.delegateClass));
      }];
  [NSNotificationCenter.defaultCenter addObserverForName:UISceneDidDisconnectNotification object:nil queue:nil
      usingBlock:^(NSNotification* n) {
        Trace(@"scene disconnects: role %@", ((UIScene*)n.object).session.role);
      }];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  [NSNotificationCenter.defaultCenter addObserverForName:UIScreenDidConnectNotification object:nil queue:nil
      usingBlock:^(NSNotification* n) { Trace(@"screen connects: %@", n.object); }];
#pragma clang diagnostic pop
}

- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)options {
  if (![scene isKindOfClass:UIWindowScene.class]) return;
  g_external = (UIWindowScene*)scene;
  Trace(@"external display connected: %@", g_external.screen);
  g_connecting = true;
  Update();
  g_connecting = false;
}

// Again once the scene is up, should the game not have moved yet
- (void)sceneWillEnterForeground:(UIScene*)scene {
  if (scene == g_external && !g_away) Update();
}
- (void)sceneDidBecomeActive:(UIScene*)scene {
  if (scene == g_external && !g_away) Update();
}

- (void)sceneDidDisconnect:(UIScene*)scene {
  if (scene != g_external) return;
  g_external = nil;
  g_placeholder = nil;
  Trace(@"external display disconnected");
  Update();
}

@end

// main.cpp: before the game opens its window, on the main thread. Update waits for the window.
void mafia::ios::startAirPlay() {
  if (@available(iOS 13.0, *)) {} else return;
  g_started = true;
  Trace(@"game started; %lu scenes connected", (unsigned long)UIApplication.sharedApplication.connectedScenes.count);
  for (UIScene* sc in UIApplication.sharedApplication.connectedScenes)
    Trace(@"  scene role %@, delegate %@", sc.session.role, NSStringFromClass([sc.delegate class]));
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  for (UIScreen* scr in UIScreen.screens)
    Trace(@"  screen %@ mirrored %@", scr, scr.mirroredScreen);
#pragma clang diagnostic pop
  // Every few seconds while there is no external scene: how many screens iOS reports.
  [NSTimer scheduledTimerWithTimeInterval:5.0 repeats:YES block:^(NSTimer* t) {
    static NSUInteger last = 1;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    const NSUInteger n = UIScreen.screens.count;
#pragma clang diagnostic pop
    if (n != last) Trace(@"screens now %lu, scenes %lu", (unsigned long)n,
                         (unsigned long)UIApplication.sharedApplication.connectedScenes.count);
    last = n;
  }];
  Update();
}

// Once a frame: the phone's controller shown while the game is away and the touch controls are in use
void mafia::ios::updateController(bool active) {
  if (!g_controller) return;
  bool show = g_away && (active || mafia::touch::touchpadActive());
  if (g_controller.hidden == show) {
    g_controller.hidden = g_ground.hidden = !show;
    g_cover_label.hidden = show || !g_away;
    if (!show) mafia::touch::reset();
    else [g_controller setNeedsDisplay];
  }
  // 30 times a second is plenty for buttons lighting up; the touches themselves reach the game at once
  static CFTimeInterval drawn;
  const CFTimeInterval now = CACurrentMediaTime();
  if (show && now - drawn > 0.03 && mafia::touch::changed()) {
    drawn = now;
    [g_controller setNeedsDisplay];
  }
  // How evenly the game runs there, for airplay.txt: its frames as made, and as the display showed them (presented)
  static CFTimeInterval first, last, worst;
  static unsigned frames, late;
  if (!g_away || now - last > 1) {
    first = last = now;
    worst = 0;
    frames = late = 0;
    return;
  }
  worst = std::max(worst, now - last);
  late += now - last > 0.025;
  last = now;
  ++frames;
  if (now - first < 10) return;
  Shown s;
  {
    std::lock_guard<std::mutex> lock(g_shown_mutex);
    s = g_shown;
    g_shown = Shown{.last = s.last};
  }
  Trace(@"last 10 s: %.1f fps made, worst %.0f ms, %u late; %u shown, worst %.0f ms, %u late", frames / (now - first),
        worst * 1000, late, s.frames, s.worst * 1000, s.late);
  first = now;
  worst = 0;
  frames = late = 0;
}

// A frame reached the external display at that time. On Metal's thread.
void mafia::ios::presented(double time) {
  if (time <= 0) return;
  std::lock_guard<std::mutex> lock(g_shown_mutex);
  const double gap = time - g_shown.last;
  g_shown.last = time;
  if (gap <= 0 || gap > 1) return;
  g_shown.worst = std::max(g_shown.worst, gap);
  g_shown.late += gap > 0.025;
  ++g_shown.frames;
}

// Whether the game is on the external display.
void mafia::ios::pictureSize(int& width, int& height) {
  if (g_width) {
    width = g_width;
    height = g_height;
  }
}

bool mafia::ios::onAirPlay() { return g_away; }

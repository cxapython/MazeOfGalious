#import <UIKit/UIKit.h>
#include <atomic>
#include <cstring>
#include <cmath>
#include "SDL_video.h"
#include "ios_save.h"
#include "ios_preferences.h"
#include "ios_touch.h"

UIViewController *mog_ios_game_controller();
void SetSFXVolume(int volume);

namespace {
NSString *const LatestFile = @"latest.sav";
NSString *const OldAutoFile = @"auto.sav";
NSString *const OldManualFile = @"manual.sav";
NSString *const StateFile = @"state.sav";
NSString *const PreviewFile = @"preview.png";
NSString *PendingLoad;
bool GameMenuVisible;
std::atomic<int> MusicLevel{127}, EffectsLevel{127};
std::atomic<bool> Muted{false};

NSString *save_root()
{
    // LiveContainer redirects HOME to the selected guest data container.
    const char *home = getenv("HOME");
    NSString *root = home && *home ? @(home) : NSHomeDirectory();
    if (!root.isAbsolutePath) return nil;
    return [root stringByAppendingPathComponent:@"Library/Application Support/MazeOfGalious"];
}

NSString *library_root()
{
    return [save_root() stringByAppendingPathComponent:@"Checkpoints"];
}

MogSaveResult missing_or_error(NSError *error)
{
    return [error.domain isEqualToString:NSCocoaErrorDomain] &&
           (error.code == NSFileReadNoSuchFileError || error.code == NSFileNoSuchFileError)
         ? MOG_SAVE_MISSING : MOG_SAVE_ERROR;
}

MogSaveResult read_checkpoint(NSString *path, void *buffer, size_t size)
{
    if (!path) return MOG_SAVE_ERROR;
    NSError *error;
    NSDictionary *attributes = [NSFileManager.defaultManager attributesOfItemAtPath:path error:&error];
    if (!attributes) return missing_or_error(error);
    if (![attributes[NSFileType] isEqualToString:NSFileTypeRegular] ||
        [attributes[NSFileSize] unsignedLongLongValue] != size) return MOG_SAVE_ERROR;
    NSData *data = [NSData dataWithContentsOfFile:path options:0 error:&error];
    if (!data || data.length != size) return MOG_SAVE_ERROR;
    memcpy(buffer, data.bytes, size);
    return MOG_SAVE_OK;
}

NSData *png_preview(const unsigned char *pixels, int width, int height, int pitch, const SDL_Palette *palette)
{
    if (!pixels || !palette || !palette->colors || palette->ncolors != 256 ||
        width <= 0 || height <= 0 || pitch < width) return nil;
    const size_t stride = size_t(width) * 4;
    NSMutableData *rgba = [NSMutableData dataWithLength:stride * height];
    auto *dst = static_cast<unsigned char *>(rgba.mutableBytes);
    for (int y = 0; y < height; ++y) {
        const auto *row = pixels + y * pitch;
        for (int x = 0; x < width; ++x) {
            const SDL_Color &c = palette->colors[row[x]];
            *dst++ = c.r; *dst++ = c.g; *dst++ = c.b; *dst++ = 255;
        }
    }
    CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)rgba);
    CGColorSpaceRef colors = CGColorSpaceCreateDeviceRGB();
    CGImageRef image = CGImageCreate(width, height, 8, 32, stride, colors,
        kCGImageAlphaNoneSkipLast | kCGBitmapByteOrder32Big, provider, nullptr, false, kCGRenderingIntentDefault);
    NSData *png = image ? UIImagePNGRepresentation([UIImage imageWithCGImage:image]) : nil;
    if (image) CGImageRelease(image);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(colors);
    return png;
}

bool append_checkpoint(NSData *state, NSData *preview)
{
    NSString *root = library_root();
    NSFileManager *fm = NSFileManager.defaultManager;
    NSError *error;
    if (!root || ![fm createDirectoryAtPath:root withIntermediateDirectories:YES attributes:nil error:&error]) return false;
    NSString *uuid = NSUUID.UUID.UUIDString;
    NSString *stage = [root stringByAppendingPathComponent:[@".tmp-" stringByAppendingString:uuid]];
    NSString *target = [root stringByAppendingPathComponent:uuid];
    // Commit the state and image together. Interrupted writes remain hidden from the list.
    if ([fm createDirectoryAtPath:stage withIntermediateDirectories:NO attributes:nil error:&error] &&
        [state writeToFile:[stage stringByAppendingPathComponent:StateFile] options:0 error:&error] &&
        [preview writeToFile:[stage stringByAppendingPathComponent:PreviewFile] options:0 error:&error] &&
        [fm moveItemAtPath:stage toPath:target error:&error]) return true;
    NSLog(@"Maze of Galious: cannot append checkpoint: %@", error);
    [fm removeItemAtPath:stage error:nil];
    return false;
}
void store_audio_preferences()
{
    NSString *root = save_root();
    if (!root || ![NSFileManager.defaultManager createDirectoryAtPath:root withIntermediateDirectories:YES attributes:nil error:nil]) return;
    NSDictionary *prefs = @{@"music": @(MusicLevel.load()), @"effects": @(EffectsLevel.load()), @"muted": @(Muted.load())};
    [prefs writeToFile:[root stringByAppendingPathComponent:@"Audio.plist"] atomically:YES];
}

bool present_game_menu(UIViewController *host, UIViewController *screen)
{
    if (!host || !host.view.window || host.presentedViewController || GameMenuVisible) return false;
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:screen];
    nav.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    nav.modalPresentationStyle = UIModalPresentationFullScreen;
    GameMenuVisible = true;
    mog_ios_touch_release_all();
    [host presentViewController:nav animated:YES completion:nil];
    return true;
}

void dismiss_game_menu(UIViewController *screen, unsigned action)
{
    [screen.navigationController.presentingViewController dismissViewControllerAnimated:YES completion:^{
        if (action) mog_ios_request_save_action(action);
        GameMenuVisible = false;
    }];
}

void confirm_rescue(UIViewController *screen)
{
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"返回城堡 D13？"
        message:@"不需要旧存档或钥匙。离开世界 1 的 A6，保留人物、血量和道具，手动档不变。"
        preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"返回城堡" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        dismiss_game_menu(screen, MOG_RESCUE_A6);
    }]];
    [screen presentViewController:alert animated:YES completion:nil];
}
} // namespace

bool mog_ios_save_menu_visible() { return GameMenuVisible; }

void mog_ios_load_audio_preferences()
{
    @autoreleasepool {
        NSString *path = [save_root() stringByAppendingPathComponent:@"Audio.plist"];
        NSDictionary *prefs = path ? [NSDictionary dictionaryWithContentsOfFile:path] : nil;
        auto level = ^int(NSString *key) {
            id value = prefs[key];
            return [value isKindOfClass:NSNumber.class] ? MAX(0, MIN(127, [value intValue])) : 127;
        };
        MusicLevel = level(@"music");
        EffectsLevel = level(@"effects");
        id mute = prefs[@"muted"];
        Muted = [mute isKindOfClass:NSNumber.class] && [mute boolValue];
    }
}

int mog_ios_music_level() { return Muted.load(std::memory_order_relaxed) ? 0 : MusicLevel.load(std::memory_order_relaxed); }
int mog_ios_effects_level() { return Muted.load(std::memory_order_relaxed) ? 0 : EffectsLevel.load(std::memory_order_relaxed); }

MogSaveResult mog_ios_read_save(bool selected, void *data, size_t size)
{
    @autoreleasepool {
        if (selected) {
            NSString *path = PendingLoad;
            PendingLoad = nil;
            return read_checkpoint(path, data, size);
        }
        NSString *root = save_root();
        const auto result = read_checkpoint([root stringByAppendingPathComponent:LatestFile], data, size);
        if (result != MOG_SAVE_MISSING) return result;
        return read_checkpoint([root stringByAppendingPathComponent:OldAutoFile], data, size);
    }
}

bool mog_ios_write_autosave(const void *data, size_t size)
{
    @autoreleasepool {
        NSString *root = save_root();
        NSError *error;
        // The previous app's two files are never overwritten by this app.
        if (!root) return false;
        if ([NSFileManager.defaultManager createDirectoryAtPath:root withIntermediateDirectories:YES
                                                     attributes:nil error:&error] &&
            [[NSData dataWithBytesNoCopy:const_cast<void *>(data) length:size freeWhenDone:NO]
                writeToFile:[root stringByAppendingPathComponent:LatestFile] options:NSDataWritingAtomic error:&error]) return true;
        NSLog(@"Maze of Galious: cannot update autosave: %@", error);
        return false;
    }
}

@interface MOGSaveEntry : NSObject
@property(nonatomic, copy) NSString *path;
@property(nonatomic, copy) NSString *preview;
@property(nonatomic, copy) NSString *location;
@property(nonatomic, copy) NSString *kind;
@property(nonatomic, strong) NSDate *date;
@end
@implementation MOGSaveEntry
@end

static void add_entry(NSMutableArray<MOGSaveEntry *> *entries, NSString *path, NSString *preview, NSString *kind)
{
    NSDictionary *attrs = [NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if (![attrs[NSFileType] isEqualToString:NSFileTypeRegular]) return;
    MOGSaveEntry *entry = [MOGSaveEntry new];
    entry.path = path;
    entry.preview = preview;
    entry.date = attrs[NSFileModificationDate];
    entry.kind = kind;
    entry.location = @"未知房间";
    // Coordinates are at the start of the v1 state. Don't read snapshots or images just to list them.
    @try {
        NSFileHandle *handle = [NSFileHandle fileHandleForReadingAtPath:path];
        NSData *header = [handle readDataUpToLength:24 error:nil];
        int map, x, y;
        if (mog_ios_checkpoint_location(header.bytes, header.length, map, x, y)) {
            NSString *world = map ? [NSString stringWithFormat:@"世界 %d", map] : @"城堡";
            entry.location = [NSString stringWithFormat:@"%@ · %C%d", world, (unichar)('A' + x), y + 1];
        }
        [handle closeFile];
    } @catch (NSException *exception) {
        NSLog(@"Maze of Galious: cannot read checkpoint header: %@", exception.name);
    }
    [entries addObject:entry];
}

static NSArray<MOGSaveEntry *> *saved_entries()
{
    NSMutableArray<MOGSaveEntry *> *entries = [NSMutableArray array];
    NSString *root = library_root();
    if (root) {
        NSArray<NSURL *> *urls = [NSFileManager.defaultManager contentsOfDirectoryAtURL:[NSURL fileURLWithPath:root isDirectory:YES]
                                 includingPropertiesForKeys:nil options:NSDirectoryEnumerationSkipsHiddenFiles error:nil];
        for (NSURL *url in urls) {
            if (![[NSUUID alloc] initWithUUIDString:url.lastPathComponent]) continue;
            add_entry(entries, [url.path stringByAppendingPathComponent:StateFile],
                      [url.path stringByAppendingPathComponent:PreviewFile], @"手动存档");
        }
    }
    NSString *base = save_root();
    if (base) {
        add_entry(entries, [base stringByAppendingPathComponent:LatestFile], nil, @"最近自动存档");
        add_entry(entries, [base stringByAppendingPathComponent:OldManualFile], nil, @"旧手动存档");
        add_entry(entries, [base stringByAppendingPathComponent:OldAutoFile], nil, @"旧自动存档");
    }
    [entries sortUsingComparator:^NSComparisonResult(MOGSaveEntry *a, MOGSaveEntry *b) {
        NSComparisonResult order = [b.date ?: NSDate.distantPast compare:a.date ?: NSDate.distantPast];
        return order == NSOrderedSame ? [a.path compare:b.path] : order;
    }];
    return entries;
}

@interface MOGSaveCell : UITableViewCell
@property(nonatomic, strong) UIImageView *previewView;
@property(nonatomic, strong) UILabel *locationView;
@property(nonatomic, strong) UILabel *detailsView;
@end
@implementation MOGSaveCell
- (instancetype)initWithStyle:(UITableViewCellStyle)style reuseIdentifier:(NSString *)reuseIdentifier
{
    self = [super initWithStyle:style reuseIdentifier:reuseIdentifier];
    if (!self) return nil;
    self.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    self.isAccessibilityElement = YES;
    self.accessibilityTraits = UIAccessibilityTraitButton;
    _previewView = [UIImageView new];
    _previewView.contentMode = UIViewContentModeScaleAspectFit;
    _previewView.tintColor = UIColor.tertiaryLabelColor;
    _previewView.backgroundColor = UIColor.tertiarySystemBackgroundColor;
    _previewView.layer.magnificationFilter = kCAFilterNearest;
    _previewView.layer.cornerRadius = 7;
    _previewView.clipsToBounds = YES;
    _locationView = [UILabel new];
    _locationView.font = [UIFont preferredFontForTextStyle:UIFontTextStyleHeadline];
    _detailsView = [UILabel new];
    _detailsView.font = [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote];
    _detailsView.textColor = UIColor.secondaryLabelColor;
    _detailsView.numberOfLines = 2;
    UIStackView *labels = [[UIStackView alloc] initWithArrangedSubviews:@[_locationView, _detailsView]];
    labels.axis = UILayoutConstraintAxisVertical;
    labels.spacing = 5;
    UIStackView *row = [[UIStackView alloc] initWithArrangedSubviews:@[_previewView, labels]];
    row.alignment = UIStackViewAlignmentCenter;
    row.spacing = 16;
    row.translatesAutoresizingMaskIntoConstraints = NO;
    [self.contentView addSubview:row];
    [NSLayoutConstraint activateConstraints:@[
        [_previewView.widthAnchor constraintEqualToConstant:128],
        [_previewView.heightAnchor constraintEqualToConstant:80],
        [row.leadingAnchor constraintEqualToAnchor:self.contentView.layoutMarginsGuide.leadingAnchor],
        [row.trailingAnchor constraintEqualToAnchor:self.contentView.layoutMarginsGuide.trailingAnchor],
        [row.topAnchor constraintEqualToAnchor:self.contentView.topAnchor constant:8],
        [row.bottomAnchor constraintEqualToAnchor:self.contentView.bottomAnchor constant:-8],
    ]];
    return self;
}
@end

@interface MOGSaveLibrary : UITableViewController
@property(nonatomic, strong) NSData *snapshot;
@property(nonatomic, strong) NSData *preview;
@property(nonatomic, strong) NSArray<MOGSaveEntry *> *entries;
@property(nonatomic, strong) NSDateFormatter *formatter;
@property(nonatomic) BOOL rescue;
@end
@implementation MOGSaveLibrary
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.title = @"存档列表";
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"关闭" style:UIBarButtonItemStylePlain
                                                                             target:self action:@selector(closeLibrary)];
    NSMutableArray<UIBarButtonItem *> *actions = [NSMutableArray array];
    if (self.snapshot) [actions addObject:[[UIBarButtonItem alloc] initWithTitle:@"新建存档" style:UIBarButtonItemStyleDone
                                                                         target:self action:@selector(createSave)]];
    if (self.rescue) [actions addObject:[[UIBarButtonItem alloc] initWithTitle:@"脱困" style:UIBarButtonItemStylePlain
                                                                       target:self action:@selector(confirmRescue)]];
    self.navigationItem.rightBarButtonItems = actions;
    self.formatter = [NSDateFormatter new];
    self.formatter.locale = [NSLocale localeWithLocaleIdentifier:@"zh_CN"];
    self.formatter.dateFormat = @"yyyy-MM-dd HH:mm:ss";
    [self.tableView registerClass:MOGSaveCell.class forCellReuseIdentifier:@"checkpoint"];
    self.tableView.estimatedRowHeight = 96;
    self.tableView.rowHeight = UITableViewAutomaticDimension;
    [self reloadEntries];
}

- (void)reloadEntries
{
    self.entries = saved_entries();
    if (self.entries.count) self.tableView.backgroundView = nil;
    else {
        UILabel *empty = [UILabel new];
        empty.text = self.snapshot ? @"没有存档 · 点右上角新建" : @"没有存档";
        empty.textAlignment = NSTextAlignmentCenter;
        empty.textColor = UIColor.secondaryLabelColor;
        self.tableView.backgroundView = empty;
    }
    [self.tableView reloadData];
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section { return self.entries.count; }

- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath
{
    MOGSaveCell *cell = [tableView dequeueReusableCellWithIdentifier:@"checkpoint" forIndexPath:indexPath];
    MOGSaveEntry *entry = self.entries[indexPath.row];
    UIImage *preview = entry.preview ? [UIImage imageWithContentsOfFile:entry.preview] : nil;
    cell.previewView.image = preview ?: [UIImage systemImageNamed:@"photo"];
    cell.previewView.contentMode = preview ? UIViewContentModeScaleAspectFit : UIViewContentModeCenter;
    cell.locationView.text = entry.location;
    NSString *date = entry.date ? [self.formatter stringFromDate:entry.date] : @"时间未知";
    cell.detailsView.text = [NSString stringWithFormat:@"%@%@\n%@", entry.kind, preview ? @"" : @" · 无截图", date];
    cell.accessibilityLabel = [NSString stringWithFormat:@"%@，%@，%@", entry.location, entry.kind, date];
    return cell;
}

- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath
{
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    MOGSaveEntry *entry = self.entries[indexPath.row];
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"载入这份存档？"
        message:[NSString stringWithFormat:@"%@\n%@\n已保存的存档不会被覆盖。", entry.location,
            entry.date ? [self.formatter stringFromDate:entry.date] : @"时间未知"] preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"载入" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        PendingLoad = entry.path;
        dismiss_game_menu(self, MOG_LOAD_SELECTED);
    }]];
    [self presentViewController:alert animated:YES completion:nil];
}

- (void)createSave
{
    if (append_checkpoint(self.snapshot, self.preview)) {
        [self reloadEntries];
        [self.tableView scrollToRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0] atScrollPosition:UITableViewScrollPositionTop animated:YES];
        UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification, @"存档成功");
    } else {
        UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"存档失败" message:@"已有存档未改动。"
            preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:alert animated:YES completion:nil];
    }
}

- (void)confirmRescue { confirm_rescue(self); }
- (void)closeLibrary { dismiss_game_menu(self, 0); }
@end

bool mog_ios_show_saves(const void *data, size_t size, const unsigned char *pixels,
                        int width, int height, int pitch, const SDL_Palette *palette, bool rescue)
{
    @autoreleasepool {
        UIViewController *host = mog_ios_game_controller();
        if (!host || !host.view.window || host.presentedViewController || GameMenuVisible) return false;
        MOGSaveLibrary *library = [[MOGSaveLibrary alloc] initWithStyle:UITableViewStyleInsetGrouped];
        if (data) {
            library.preview = png_preview(pixels, width, height, pitch, palette);
            if (!library.preview) return false;
            library.snapshot = [NSData dataWithBytes:data length:size];
        }
        library.rescue = rescue;
        return present_game_menu(host, library);
    }
}

@interface MOGAudioSettings : UITableViewController
@end
@implementation MOGAudioSettings
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.title = @"声音";
    self.tableView.rowHeight = 60;
}
- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section { return 3; }
- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath
{
    UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
    cell.selectionStyle = UITableViewCellSelectionStyleNone;
    if (indexPath.row == 0) {
        UISwitch *control = [UISwitch new];
        control.on = Muted;
        control.accessibilityLabel = @"静音";
        [control addTarget:self action:@selector(muteChanged:) forControlEvents:UIControlEventValueChanged];
        cell.accessoryView = control;
        cell.textLabel.text = @"静音";
        return cell;
    }
    const bool music = indexPath.row == 1;
    const int level = music ? MusicLevel.load() : EffectsLevel.load();
    UILabel *label = [UILabel new];
    label.text = music ? @"音乐音量" : @"音效音量";
    label.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    label.isAccessibilityElement = NO;
    UILabel *value = [UILabel new];
    value.text = [NSString stringWithFormat:@"%d%%", (level * 100 + 63) / 127];
    value.textAlignment = NSTextAlignmentRight;
    value.font = [UIFont monospacedDigitSystemFontOfSize:15 weight:UIFontWeightMedium];
    value.textColor = UIColor.secondaryLabelColor;
    UISlider *slider = [UISlider new];
    slider.maximumValue = 127;
    slider.value = level;
    slider.continuous = NO;
    slider.tag = indexPath.row;
    slider.accessibilityLabel = label.text;
    slider.accessibilityValue = value.text;
    [slider addTarget:self action:@selector(volumeChanged:) forControlEvents:UIControlEventValueChanged];
    UIStackView *row = [[UIStackView alloc] initWithArrangedSubviews:@[label, slider, value]];
    row.alignment = UIStackViewAlignmentCenter;
    row.translatesAutoresizingMaskIntoConstraints = NO;
    row.spacing = 14;
    [cell.contentView addSubview:row];
    [NSLayoutConstraint activateConstraints:@[
        [label.widthAnchor constraintEqualToConstant:84],
        [value.widthAnchor constraintEqualToConstant:48],
        [row.leadingAnchor constraintEqualToAnchor:cell.contentView.layoutMarginsGuide.leadingAnchor],
        [row.trailingAnchor constraintEqualToAnchor:cell.contentView.layoutMarginsGuide.trailingAnchor],
        [row.centerYAnchor constraintEqualToAnchor:cell.contentView.centerYAnchor],
    ]];
    return cell;
}
- (void)muteChanged:(UISwitch *)control
{
    Muted = control.on;
    SetSFXVolume(mog_ios_effects_level());
    store_audio_preferences();
}
- (void)volumeChanged:(UISlider *)slider
{
    const int level = std::lround(slider.value);
    if (slider.tag == 1) MusicLevel = level;
    else {
        EffectsLevel = level;
        SetSFXVolume(mog_ios_effects_level());
    }
    store_audio_preferences();
    [self.tableView reloadRowsAtIndexPaths:@[[NSIndexPath indexPathForRow:slider.tag inSection:0]]
                         withRowAnimation:UITableViewRowAnimationNone];
}
@end

@interface MOGSettingsMenu : UITableViewController
@property(nonatomic) BOOL inRoom;
@property(nonatomic) BOOL paused;
@property(nonatomic) BOOL rescue;
@property(nonatomic, strong) NSArray<NSArray *> *choices;
@end
@implementation MOGSettingsMenu
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.title = @"游戏设置";
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"关闭" style:UIBarButtonItemStylePlain
                                                                              target:self action:@selector(closeSettings)];
    NSMutableArray<NSArray *> *choices = [NSMutableArray array];
    if (self.rescue) [choices addObject:@[@"脱困：返回城堡", @"lifepreserver", @(MOG_RESCUE_A6)]];
    if (self.inRoom) {
        [choices addObject:@[@"存档列表", @"photo.on.rectangle", @(MOG_OPEN_GAME_SAVES)]];
        [choices addObject:@[@"输入咒语", @"textformat.abc", @(MOG_PROMPT_SPELL)]];
        [choices addObject:@[self.paused ? @"继续游戏" : @"暂停游戏", self.paused ? @"play" : @"pause", @(MOG_MENU_PAUSE)]];
    }
    [choices addObject:@[@"声音", @"speaker.wave.2", @0]];
    [choices addObject:self.inRoom ? @[@"返回标题", @"rectangle.portrait.and.arrow.right", @(MOG_RETURN_TITLE)]
                                   : @[@"返回上一层", @"arrow.uturn.backward", @(MOG_MENU_BACK)]];
    self.choices = choices;
    self.tableView.rowHeight = 45;
}
- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section { return self.choices.count; }
- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath
{
    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:@"setting"];
    if (!cell) cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"setting"];
    NSArray *choice = self.choices[indexPath.row];
    cell.textLabel.text = choice[0];
    cell.imageView.image = [UIImage systemImageNamed:choice[1]];
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    cell.isAccessibilityElement = YES;
    cell.accessibilityLabel = choice[0];
    cell.accessibilityTraits = UIAccessibilityTraitButton;
    return cell;
}
- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath
{
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    const unsigned action = [self.choices[indexPath.row][2] unsignedIntValue];
    if (action == 0) {
        [self.navigationController pushViewController:[[MOGAudioSettings alloc] initWithStyle:UITableViewStyleInsetGrouped] animated:YES];
    } else if (action == MOG_RESCUE_A6) {
        confirm_rescue(self);
    } else if (action == MOG_RETURN_TITLE) {
        UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"返回标题？" message:@"已有的手动存档不会被覆盖。"
            preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
        [alert addAction:[UIAlertAction actionWithTitle:@"返回标题" style:UIAlertActionStyleDefault handler:^(UIAlertAction *choice) {
            dismiss_game_menu(self, action);
        }]];
        [self presentViewController:alert animated:YES completion:nil];
    } else {
        dismiss_game_menu(self, action);
    }
}
- (void)closeSettings { dismiss_game_menu(self, 0); }
@end

bool mog_ios_show_game_settings(bool in_room, bool paused, bool rescue)
{
    @autoreleasepool {
        MOGSettingsMenu *menu = [[MOGSettingsMenu alloc] initWithStyle:UITableViewStyleInsetGrouped];
        menu.inRoom = in_room;
        menu.paused = paused;
        menu.rescue = rescue;
        return present_game_menu(mog_ios_game_controller(), menu);
    }
}

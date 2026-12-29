// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio native iPadOS 15.0+ / iOS 15.0+ UIKit application shell.
// Pure Objective-C (-fobjc-arc, zero C++ STL). Communicates with the C++26
// core/network/audio modules exclusively through the C ABI in ios_bridge.h.

#import <UIKit/UIKit.h>
#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>
#import <MediaPlayer/MediaPlayer.h>
#import <AudioToolbox/AudioToolbox.h>
#import <QuartzCore/QuartzCore.h>
#import <CoreGraphics/CoreGraphics.h>

#import "ios_bridge.h"

#pragma mark - Design Helpers

static UIColor *PRAccentColor(void) {
  return [UIColor colorWithRed:0.32 green:0.56 blue:1.0 alpha:1.0];
}

static UIColor *PRCardBackgroundColor(void) {
  return [UIColor secondarySystemGroupedBackgroundColor];
}

static UIColor *PRGroupedBackgroundColor(void) {
  return [UIColor systemGroupedBackgroundColor];
}

static UIColor *PRUniqueColor(void) {
  return [UIColor colorWithRed:0.18 green:0.72 blue:0.42 alpha:1.0];
}

static UIColor *PRWarningColor(void) {
  return [UIColor colorWithRed:0.95 green:0.56 blue:0.18 alpha:1.0];
}

static UILabel *PRMakeLabel(UIFont *font, UIColor *color) {
  UILabel *label = [[UILabel alloc] init];
  label.translatesAutoresizingMaskIntoConstraints = NO;
  label.font = font;
  label.textColor = color;
  label.numberOfLines = 0;
  return label;
}

static UIButton *PRMakePillButton(NSString *title, UIColor *bg, UIColor *fg) {
  UIButton *btn = [UIButton buttonWithType:UIButtonTypeSystem];
  btn.translatesAutoresizingMaskIntoConstraints = NO;
  [btn setTitle:title forState:UIControlStateNormal];
  [btn setTitleColor:fg forState:UIControlStateNormal];
  btn.titleLabel.font = [UIFont systemFontOfSize:14.0 weight:UIFontWeightSemibold];
  btn.backgroundColor = bg;
  btn.layer.cornerRadius = 12.0;
  btn.contentEdgeInsets = UIEdgeInsetsMake(10.0, 14.0, 10.0, 14.0);
  btn.titleLabel.adjustsFontSizeToFitWidth = YES;
  btn.titleLabel.minimumScaleFactor = 0.8;
  return btn;
}

static UIView *PRMakeCardView(void) {
  UIView *card = [[UIView alloc] init];
  card.translatesAutoresizingMaskIntoConstraints = NO;
  card.backgroundColor = PRCardBackgroundColor();
  card.layer.cornerRadius = 18.0;
  card.layer.borderWidth = 1.0;
  card.layer.borderColor = [UIColor separatorColor].CGColor;
  return card;
}

#pragma mark - Spectrum Visualizer View

@interface PRSpectrumView : UIView
@property(nonatomic, copy) NSArray<NSNumber *> *bars;
@property(nonatomic, assign) BOOL active;
@property(nonatomic, strong) UIColor *barColor;
- (void)setBarsArray:(NSArray<NSNumber *> *)bars active:(BOOL)active;
@end

@implementation PRSpectrumView {
  float _values[24];
}

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    self.translatesAutoresizingMaskIntoConstraints = NO;
    self.backgroundColor = [UIColor tertiarySystemGroupedBackgroundColor];
    self.layer.cornerRadius = 12.0;
    self.layer.masksToBounds = YES;
    self.opaque = YES;
    _barColor = PRAccentColor();
    memset(_values, 0, sizeof(_values));
  }
  return self;
}

- (void)setBarsArray:(NSArray<NSNumber *> *)bars active:(BOOL)active {
  _active = active;
  NSUInteger count = MIN(bars.count, (NSUInteger)24);
  for (NSUInteger i = 0; i < 24; i++) {
    if (i < count) {
      _values[i] = MAX(0.02f, MIN(1.0f, bars[i].floatValue));
    } else {
      _values[i] = 0.02f;
    }
  }
  [self setNeedsDisplay];
}

- (void)drawRect:(CGRect)rect {
  [super drawRect:rect];
  CGContextRef ctx = UIGraphicsGetCurrentContext();
  if (!ctx) return;

  CGFloat w = CGRectGetWidth(rect);
  CGFloat h = CGRectGetHeight(rect);
  const int count = 24;
  CGFloat gap = 3.0;
  CGFloat padX = 8.0;
  CGFloat padY = 6.0;
  CGFloat usableW = MAX(1.0, w - padX * 2.0 - gap * (count - 1));
  CGFloat barW = usableW / (CGFloat)count;
  CGFloat maxBarH = MAX(2.0, h - padY * 2.0);

  CGContextSetFillColorWithColor(ctx, _barColor.CGColor);
  for (int i = 0; i < count; i++) {
    CGFloat v = _active ? (CGFloat)_values[i] : 0.05;
    v = MAX(0.05, MIN(1.0, v));
    CGFloat barH = MAX(3.0, v * maxBarH);
    CGFloat x = padX + (CGFloat)i * (barW + gap);
    CGFloat y = h - padY - barH;
    CGRect barRect = CGRectMake(x, y, MAX(2.0, barW), barH);
    UIBezierPath *path = [UIBezierPath bezierPathWithRoundedRect:barRect cornerRadius:MIN(barW * 0.5, 3.0)];
    CGContextAddPath(ctx, path.CGPath);
    CGContextFillPath(ctx);
  }
}

@end

#pragma mark - Base Tab View Controller

@interface PRStateViewController : UIViewController
- (void)applyState:(NSDictionary *)state;
@end

@implementation PRStateViewController
- (void)applyState:(NSDictionary *)state {
  (void)state;
}
@end

#pragma mark - Sleep Timer Picker View Controller

@interface PRSleepTimerPickerViewController
    : UIViewController <UIPickerViewDataSource, UIPickerViewDelegate>
@property(nonatomic, assign) NSInteger initialRemainingSec;
@property(nonatomic, assign) NSInteger selectedHours;
@property(nonatomic, assign) NSInteger selectedMinutes;
@property(nonatomic, strong) UILabel *readoutLabel;
@property(nonatomic, strong) UIPickerView *pickerView;
@property(nonatomic, copy) NSArray<UIButton *> *presetButtons;
@property(nonatomic, copy) NSArray<NSNumber *> *presetMinutes;
- (instancetype)initWithInitialRemainingSec:(NSInteger)remainingSec;
@end

@implementation PRSleepTimerPickerViewController

- (instancetype)initWithInitialRemainingSec:(NSInteger)remainingSec {
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _initialRemainingSec = MAX(0, remainingSec);
    if ([[UIDevice currentDevice] userInterfaceIdiom] == UIUserInterfaceIdiomPad) {
      self.modalPresentationStyle = UIModalPresentationFormSheet;
    } else {
      self.modalPresentationStyle = UIModalPresentationPageSheet;
    }
    self.preferredContentSize = CGSizeMake(420.0, 490.0);

    NSInteger totalMinutes = 30;
    if (_initialRemainingSec > 0) {
      // Round the live remaining duration to the nearest 5-minute step.
      totalMinutes = ((_initialRemainingSec + 150) / 300) * 5;
      if (totalMinutes < 5) {
        totalMinutes = 5;
      }
    }
    if (totalMinutes > 12 * 60 + 55) {
      totalMinutes = 12 * 60 + 55;
    }
    _selectedHours = MIN((NSInteger)12, totalMinutes / 60);
    _selectedMinutes = MIN((NSInteger)55, ((totalMinutes % 60) / 5) * 5);
  }
  return self;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = @"Sleep Timer";
  self.view.backgroundColor = PRGroupedBackgroundColor();

  UIScrollView *scrollView = [[UIScrollView alloc] init];
  scrollView.translatesAutoresizingMaskIntoConstraints = NO;
  scrollView.alwaysBounceVertical = YES;
  [self.view addSubview:scrollView];

  UIStackView *stack = [[UIStackView alloc] init];
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  stack.axis = UILayoutConstraintAxisVertical;
  stack.alignment = UIStackViewAlignmentFill;
  stack.spacing = 14.0;
  [scrollView addSubview:stack];

  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [scrollView.topAnchor constraintEqualToAnchor:safe.topAnchor],
    [scrollView.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor],
    [scrollView.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor],
    [scrollView.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor],
    [stack.topAnchor constraintEqualToAnchor:scrollView.contentLayoutGuide.topAnchor constant:20.0],
    [stack.bottomAnchor constraintEqualToAnchor:scrollView.contentLayoutGuide.bottomAnchor constant:-20.0],
    [stack.leadingAnchor constraintEqualToAnchor:scrollView.frameLayoutGuide.leadingAnchor constant:20.0],
    [stack.trailingAnchor constraintEqualToAnchor:scrollView.frameLayoutGuide.trailingAnchor constant:-20.0],
  ]];

  UILabel *titleLabel = PRMakeLabel([UIFont systemFontOfSize:22.0 weight:UIFontWeightBold],
                                    [UIColor labelColor]);
  titleLabel.text = @"Sleep Timer";
  titleLabel.textAlignment = NSTextAlignmentCenter;

  self.readoutLabel =
      PRMakeLabel([UIFont monospacedDigitSystemFontOfSize:44.0 weight:UIFontWeightBold],
                  PRAccentColor());
  self.readoutLabel.textAlignment = NSTextAlignmentCenter;
  self.readoutLabel.text = [NSString stringWithFormat:@"%02ld:%02ld",
                                                     (long)self.selectedHours,
                                                     (long)self.selectedMinutes];

  UIView *pickerCard = [[UIView alloc] init];
  pickerCard.translatesAutoresizingMaskIntoConstraints = NO;
  pickerCard.backgroundColor = PRCardBackgroundColor();
  pickerCard.layer.cornerRadius = 14.0;
  pickerCard.layer.borderWidth = 1.0;
  pickerCard.layer.borderColor = [UIColor separatorColor].CGColor;
  pickerCard.clipsToBounds = YES;

  self.pickerView = [[UIPickerView alloc] init];
  self.pickerView.translatesAutoresizingMaskIntoConstraints = NO;
  self.pickerView.backgroundColor = [UIColor clearColor];
  self.pickerView.dataSource = self;
  self.pickerView.delegate = self;
  [pickerCard addSubview:self.pickerView];

  [NSLayoutConstraint activateConstraints:@[
    [self.pickerView.topAnchor constraintEqualToAnchor:pickerCard.topAnchor],
    [self.pickerView.bottomAnchor constraintEqualToAnchor:pickerCard.bottomAnchor],
    [self.pickerView.leadingAnchor constraintEqualToAnchor:pickerCard.leadingAnchor],
    [self.pickerView.trailingAnchor constraintEqualToAnchor:pickerCard.trailingAnchor],
    [pickerCard.heightAnchor constraintEqualToConstant:216.0],
  ]];

  NSArray<NSString *> *presetTitles = @[ @"Off", @"15m", @"30m", @"45m", @"1h", @"2h" ];
  self.presetMinutes = @[ @0, @15, @30, @45, @60, @120 ];

  UIStackView *presetsRow = [[UIStackView alloc] init];
  presetsRow.axis = UILayoutConstraintAxisHorizontal;
  presetsRow.spacing = 6.0;
  presetsRow.distribution = UIStackViewDistributionFillEqually;

  NSMutableArray<UIButton *> *presets = [NSMutableArray array];
  for (NSUInteger i = 0; i < presetTitles.count; i++) {
    UIButton *btn = [UIButton buttonWithType:UIButtonTypeSystem];
    btn.translatesAutoresizingMaskIntoConstraints = NO;
    [btn setTitle:presetTitles[i] forState:UIControlStateNormal];
    [btn setTitleColor:[UIColor labelColor] forState:UIControlStateNormal];
    btn.titleLabel.font = [UIFont systemFontOfSize:13.0 weight:UIFontWeightSemibold];
    btn.titleLabel.adjustsFontSizeToFitWidth = YES;
    btn.titleLabel.minimumScaleFactor = 0.75;
    btn.backgroundColor = [UIColor tertiarySystemFillColor];
    btn.layer.cornerRadius = 10.0;
    btn.tag = self.presetMinutes[i].integerValue;
    [btn.heightAnchor constraintGreaterThanOrEqualToConstant:38.0].active = YES;
    [btn addTarget:self
                  action:@selector(onPresetTapped:)
        forControlEvents:UIControlEventTouchUpInside];
    [presets addObject:btn];
    [presetsRow addArrangedSubview:btn];
  }
  self.presetButtons = [presets copy];

  UIStackView *actionsRow = [[UIStackView alloc] init];
  actionsRow.axis = UILayoutConstraintAxisHorizontal;
  actionsRow.spacing = 12.0;
  actionsRow.distribution = UIStackViewDistributionFillEqually;

  UIButton *cancelBtn = PRMakePillButton(@"Cancel", [UIColor tertiarySystemFillColor],
                                         [UIColor labelColor]);
  [cancelBtn addTarget:self
                 action:@selector(onCancelTapped)
       forControlEvents:UIControlEventTouchUpInside];
  [cancelBtn.heightAnchor constraintGreaterThanOrEqualToConstant:44.0].active = YES;

  UIButton *setBtn = PRMakePillButton(@"Set Timer", PRAccentColor(), [UIColor whiteColor]);
  [setBtn addTarget:self
                 action:@selector(onSetTimerTapped)
       forControlEvents:UIControlEventTouchUpInside];
  [setBtn.heightAnchor constraintGreaterThanOrEqualToConstant:44.0].active = YES;

  [actionsRow addArrangedSubview:cancelBtn];
  [actionsRow addArrangedSubview:setBtn];

  [stack addArrangedSubview:titleLabel];
  [stack addArrangedSubview:self.readoutLabel];
  [stack addArrangedSubview:pickerCard];
  [stack addArrangedSubview:presetsRow];
  [stack addArrangedSubview:actionsRow];

  [self.pickerView selectRow:self.selectedHours inComponent:0 animated:NO];
  [self.pickerView selectRow:self.selectedMinutes / 5 inComponent:1 animated:NO];
  [self updateReadout];
}

- (void)updateReadout {
  self.readoutLabel.text = [NSString stringWithFormat:@"%02ld:%02ld",
                                                     (long)self.selectedHours,
                                                     (long)self.selectedMinutes];
  NSInteger totalMinutes = self.selectedHours * 60 + self.selectedMinutes;
  for (NSUInteger i = 0; i < self.presetButtons.count; i++) {
    UIButton *btn = self.presetButtons[i];
    BOOL active = (self.presetMinutes[i].integerValue == totalMinutes);
    btn.backgroundColor = active ? PRAccentColor() : [UIColor tertiarySystemFillColor];
    [btn setTitleColor:(active ? [UIColor whiteColor] : [UIColor labelColor])
              forState:UIControlStateNormal];
  }
}

- (void)onPresetTapped:(UIButton *)sender {
  int minutes = (int)sender.tag;
  pradio_ios_set_sleep_timer_minutes(minutes);
  [self dismissViewControllerAnimated:YES completion:nil];
}

- (void)onCancelTapped {
  [self dismissViewControllerAnimated:YES completion:nil];
}

- (void)onSetTimerTapped {
  NSInteger hoursRow = [self.pickerView selectedRowInComponent:0];
  NSInteger minutesRow = [self.pickerView selectedRowInComponent:1];
  if (hoursRow < 0 || hoursRow > 12) {
    hoursRow = self.selectedHours;
  }
  if (minutesRow < 0 || minutesRow > 11) {
    minutesRow = self.selectedMinutes / 5;
  }
  int minutes = (int)(hoursRow * 60 + minutesRow * 5);
  pradio_ios_set_sleep_timer_minutes(minutes);
  [self dismissViewControllerAnimated:YES completion:nil];
}

#pragma mark UIPickerViewDataSource / UIPickerViewDelegate

- (NSInteger)numberOfComponentsInPickerView:(UIPickerView *)pickerView {
  (void)pickerView;
  return 2;
}

- (NSInteger)pickerView:(UIPickerView *)pickerView numberOfRowsInComponent:(NSInteger)component {
  (void)pickerView;
  return component == 0 ? 13 : 12;
}

- (CGFloat)pickerView:(UIPickerView *)pickerView widthForComponent:(NSInteger)component {
  (void)pickerView;
  (void)component;
  return 120.0;
}

- (NSString *)pickerView:(UIPickerView *)pickerView
             titleForRow:(NSInteger)row
            forComponent:(NSInteger)component {
  (void)pickerView;
  if (component == 0) {
    return row == 1 ? @"1 hour" : [NSString stringWithFormat:@"%ld hours", (long)row];
  }
  return [NSString stringWithFormat:@"%02ld min", (long)(row * 5)];
}

- (NSAttributedString *)pickerView:(UIPickerView *)pickerView
             attributedTitleForRow:(NSInteger)row
                      forComponent:(NSInteger)component {
  NSString *title =
      [self pickerView:pickerView titleForRow:row forComponent:component] ?: @"";
  NSMutableParagraphStyle *style = [[NSMutableParagraphStyle alloc] init];
  style.alignment = NSTextAlignmentCenter;
  return [[NSAttributedString alloc]
      initWithString:title
          attributes:@{
            NSFontAttributeName :
                [UIFont monospacedDigitSystemFontOfSize:19.0 weight:UIFontWeightSemibold],
            NSForegroundColorAttributeName : [UIColor labelColor],
            NSParagraphStyleAttributeName : style,
          }];
}

- (void)pickerView:(UIPickerView *)pickerView
      didSelectRow:(NSInteger)row
       inComponent:(NSInteger)component {
  (void)pickerView;
  if (component == 0) {
    self.selectedHours = row;
  } else {
    self.selectedMinutes = row * 5;
  }
  [self updateReadout];
}

@end

#pragma mark - Now Playing View Controller

@interface PRNowPlayingViewController : PRStateViewController <UITextFieldDelegate>
@property(nonatomic, strong) UIScrollView *scrollView;
@property(nonatomic, strong) UIStackView *contentStack;
@property(nonatomic, strong) UILabel *statusPill;
@property(nonatomic, strong) UILabel *stationLabel;
@property(nonatomic, strong) UILabel *trackLabel;
@property(nonatomic, strong) UILabel *codecPill;
@property(nonatomic, strong) UILabel *noveltyPill;
@property(nonatomic, strong) PRSpectrumView *spectrumView;
@property(nonatomic, strong) UIProgressView *vuLeftBar;
@property(nonatomic, strong) UIProgressView *vuRightBar;
@property(nonatomic, strong) UIProgressView *noveltyBar;
@property(nonatomic, strong) UILabel *noveltyCaption;
@property(nonatomic, strong) UIButton *prevButton;
@property(nonatomic, strong) UIButton *playStopButton;
@property(nonatomic, strong) UIButton *nextButton;
@property(nonatomic, strong) UIButton *shuffleButton;
@property(nonatomic, strong) UIButton *nextUniqueButton;
@property(nonatomic, strong) UIButton *muteButton;
@property(nonatomic, strong) UIButton *markHeardButton;
@property(nonatomic, strong) UIButton *pinButton;
@property(nonatomic, strong) UIButton *speakButton;
@property(nonatomic, strong) UIButton *identifyButton;
@property(nonatomic, strong) UIButton *checkButton;
@property(nonatomic, strong) UIButton *shareButton;
@property(nonatomic, strong) UIButton *historyButton;
@property(nonatomic, strong) UIButton *recordButton;
@property(nonatomic, strong) UIView *alarmBannerView;
@property(nonatomic, strong) UILabel *alarmBannerLabel;
@property(nonatomic, strong) NSDictionary *latestState;
@property(nonatomic, strong) UILabel *recordingNote;
@property(nonatomic, strong) UILabel *translationNote;
@property(nonatomic, strong) UILabel *audioIdNote;
@property(nonatomic, strong) UILabel *volumeLabel;
@property(nonatomic, strong) UISlider *volumeSlider;
@property(nonatomic, strong) UIButton *sleepOffButton;
@property(nonatomic, strong) UIButton *sleep15Button;
@property(nonatomic, strong) UIButton *sleep30Button;
@property(nonatomic, strong) UIButton *sleep60Button;
@property(nonatomic, strong) UIButton *sleepCustomButton;
@property(nonatomic, strong) UILabel *toastLabel;
@property(nonatomic, copy) NSString *lastToast;
@property(nonatomic, assign) BOOL sliderDragging;
@property(nonatomic, assign) NSInteger sleepRemainingSec;
@end

@implementation PRNowPlayingViewController

- (void)dealloc {
  [[NSNotificationCenter defaultCenter] removeObserver:self];
}

- (void)updateVolumeUI:(float)volume {
  float clamped = MAX(0.0f, MIN(1.0f, volume));
  self.volumeSlider.value = clamped;
  NSInteger sleepSec = self.sleepRemainingSec;
  NSString *sleepStr = sleepSec > 0
                           ? [NSString stringWithFormat:@"%ldm %lds",
                                                        (long)(sleepSec / 60),
                                                        (long)(sleepSec % 60)]
                           : @"Off";
  self.volumeLabel.text = [NSString stringWithFormat:@"App Volume: %d%%  •  Sleep Timer: %@",
                                                     (int)lround(clamped * 100.0), sleepStr];
}

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = @"Now Playing";
  self.view.backgroundColor = PRGroupedBackgroundColor();

  self.scrollView = [[UIScrollView alloc] init];
  self.scrollView.translatesAutoresizingMaskIntoConstraints = NO;
  self.scrollView.alwaysBounceVertical = YES;
  self.scrollView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
  [self.view addSubview:self.scrollView];

  self.contentStack = [[UIStackView alloc] init];
  self.contentStack.translatesAutoresizingMaskIntoConstraints = NO;
  self.contentStack.axis = UILayoutConstraintAxisVertical;
  self.contentStack.spacing = 16.0;
  self.contentStack.alignment = UIStackViewAlignmentFill;
  [self.scrollView addSubview:self.contentStack];

  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [self.scrollView.topAnchor constraintEqualToAnchor:safe.topAnchor],
    [self.scrollView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
    [self.scrollView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.scrollView.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
    [self.contentStack.topAnchor constraintEqualToAnchor:self.scrollView.contentLayoutGuide.topAnchor constant:16.0],
    [self.contentStack.bottomAnchor constraintEqualToAnchor:self.scrollView.contentLayoutGuide.bottomAnchor constant:-24.0],
    [self.contentStack.centerXAnchor constraintEqualToAnchor:self.scrollView.frameLayoutGuide.centerXAnchor],
    [self.contentStack.leadingAnchor constraintGreaterThanOrEqualToAnchor:self.scrollView.frameLayoutGuide.leadingAnchor constant:16.0],
    [self.contentStack.trailingAnchor constraintLessThanOrEqualToAnchor:self.scrollView.frameLayoutGuide.trailingAnchor constant:-16.0],
    [self.contentStack.widthAnchor constraintLessThanOrEqualToConstant:720.0],
  ]];

  NSLayoutConstraint *fillWidth = [self.contentStack.widthAnchor
      constraintEqualToAnchor:self.scrollView.frameLayoutGuide.widthAnchor
                     constant:-32.0];
  fillWidth.priority = UILayoutPriorityDefaultHigh - 1;
  fillWidth.active = YES;

  [self buildHeader];
  [self buildAlarmBanner];
  [self buildHeroCard];
  [self buildUtilityCard];
  [self buildToastBanner];
}

- (void)buildHeader {
  UIStackView *headerRow = [[UIStackView alloc] init];
  headerRow.axis = UILayoutConstraintAxisHorizontal;
  headerRow.alignment = UIStackViewAlignmentCenter;
  headerRow.spacing = 10.0;

  UILabel *title = PRMakeLabel([UIFont systemFontOfSize:24.0 weight:UIFontWeightBold],
                               [UIColor labelColor]);
  title.text = @"Progressive Radio";
  [title setContentHuggingPriority:UILayoutPriorityDefaultLow - 10
                    forAxis:UILayoutConstraintAxisHorizontal];

  self.statusPill = PRMakeLabel([UIFont systemFontOfSize:12.0 weight:UIFontWeightSemibold],
                                [UIColor secondaryLabelColor]);
  self.statusPill.text = @"  Idle  ";
  self.statusPill.textAlignment = NSTextAlignmentCenter;
  self.statusPill.backgroundColor = PRCardBackgroundColor();
  self.statusPill.layer.cornerRadius = 11.0;
  self.statusPill.layer.masksToBounds = YES;
  self.statusPill.numberOfLines = 1;
  [self.statusPill setContentCompressionResistancePriority:UILayoutPriorityRequired
                                                    forAxis:UILayoutConstraintAxisHorizontal];

  [headerRow addArrangedSubview:title];
  [headerRow addArrangedSubview:self.statusPill];
  [self.contentStack addArrangedSubview:headerRow];
}

- (void)buildAlarmBanner {
  UIView *banner = [[UIView alloc] init];
  banner.backgroundColor = PRAccentColor();
  banner.layer.cornerRadius = 16.0;
  banner.hidden = YES;

  UIStackView *stack = [[UIStackView alloc] init];
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  stack.axis = UILayoutConstraintAxisVertical;
  stack.spacing = 8.0;
  [banner addSubview:stack];
  [NSLayoutConstraint activateConstraints:@[
    [stack.topAnchor constraintEqualToAnchor:banner.topAnchor constant:12.0],
    [stack.bottomAnchor constraintEqualToAnchor:banner.bottomAnchor constant:-12.0],
    [stack.leadingAnchor constraintEqualToAnchor:banner.leadingAnchor constant:14.0],
    [stack.trailingAnchor constraintEqualToAnchor:banner.trailingAnchor constant:-14.0],
  ]];

  self.alarmBannerLabel = PRMakeLabel([UIFont systemFontOfSize:16.0 weight:UIFontWeightBold],
                                      [UIColor whiteColor]);
  self.alarmBannerLabel.text = @"Radio Alarm Ringing";

  UIStackView *btnRow = [[UIStackView alloc] init];
  btnRow.axis = UILayoutConstraintAxisHorizontal;
  btnRow.spacing = 8.0;
  btnRow.distribution = UIStackViewDistributionFillEqually;

  UIButton *snoozeBtn = PRMakePillButton(@"Snooze (5m)", PRCardBackgroundColor(), [UIColor labelColor]);
  [snoozeBtn addTarget:self action:@selector(onSnoozeAlarmTapped) forControlEvents:UIControlEventTouchUpInside];

  UIButton *dismissBtn = PRMakePillButton(@"Dismiss", [UIColor systemRedColor], [UIColor whiteColor]);
  [dismissBtn addTarget:self action:@selector(onDismissAlarmTapped) forControlEvents:UIControlEventTouchUpInside];

  [btnRow addArrangedSubview:snoozeBtn];
  [btnRow addArrangedSubview:dismissBtn];
  [stack addArrangedSubview:self.alarmBannerLabel];
  [stack addArrangedSubview:btnRow];

  self.alarmBannerView = banner;
  [self.contentStack addArrangedSubview:banner];
}

- (void)buildHeroCard {
  UIView *card = PRMakeCardView();
  UIStackView *stack = [[UIStackView alloc] init];
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  stack.axis = UILayoutConstraintAxisVertical;
  stack.spacing = 12.0;
  stack.alignment = UIStackViewAlignmentFill;
  [card addSubview:stack];
  [NSLayoutConstraint activateConstraints:@[
    [stack.topAnchor constraintEqualToAnchor:card.topAnchor constant:16.0],
    [stack.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-16.0],
    [stack.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16.0],
    [stack.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16.0],
  ]];

  self.stationLabel = PRMakeLabel([UIFont systemFontOfSize:23.0 weight:UIFontWeightBold],
                                  [UIColor labelColor]);
  self.stationLabel.text = @"Select a station to listen";

  self.trackLabel = PRMakeLabel([UIFont systemFontOfSize:16.0 weight:UIFontWeightMedium],
                                [UIColor secondaryLabelColor]);
  self.trackLabel.text = @"Open Favorites or Explore to begin";

  UIStackView *chipsRow = [[UIStackView alloc] init];
  chipsRow.axis = UILayoutConstraintAxisHorizontal;
  chipsRow.spacing = 8.0;
  chipsRow.alignment = UIStackViewAlignmentCenter;

  self.codecPill = PRMakeLabel([UIFont systemFontOfSize:12.0 weight:UIFontWeightSemibold],
                               [UIColor secondaryLabelColor]);
  self.codecPill.text = @"  Idle  ";
  self.codecPill.numberOfLines = 1;
  self.codecPill.layer.cornerRadius = 10.0;
  self.codecPill.layer.masksToBounds = YES;
  self.codecPill.backgroundColor = [UIColor tertiarySystemGroupedBackgroundColor];

  self.noveltyPill = PRMakeLabel([UIFont systemFontOfSize:12.0 weight:UIFontWeightSemibold],
                                 [UIColor whiteColor]);
  self.noveltyPill.text = @"  Unique  --%  ";
  self.noveltyPill.numberOfLines = 1;
  self.noveltyPill.textAlignment = NSTextAlignmentCenter;
  self.noveltyPill.layer.cornerRadius = 10.0;
  self.noveltyPill.layer.masksToBounds = YES;
  self.noveltyPill.backgroundColor = PRUniqueColor();

  [chipsRow addArrangedSubview:self.codecPill];
  [chipsRow addArrangedSubview:self.noveltyPill];
  UIView *spacer = [[UIView alloc] init];
  [spacer setContentHuggingPriority:UILayoutPriorityDefaultLow - 100
                     forAxis:UILayoutConstraintAxisHorizontal];
  [chipsRow addArrangedSubview:spacer];

  self.spectrumView = [[PRSpectrumView alloc] initWithFrame:CGRectZero];
  [self.spectrumView.heightAnchor constraintEqualToConstant:80.0].active = YES;

  self.vuLeftBar = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
  self.vuLeftBar.translatesAutoresizingMaskIntoConstraints = NO;
  self.vuLeftBar.progressTintColor = PRAccentColor();
  self.vuLeftBar.trackTintColor = [UIColor tertiarySystemGroupedBackgroundColor];
  self.vuLeftBar.layer.cornerRadius = 2.5;
  self.vuLeftBar.clipsToBounds = YES;
  [self.vuLeftBar.heightAnchor constraintEqualToConstant:5.0].active = YES;

  self.vuRightBar = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
  self.vuRightBar.translatesAutoresizingMaskIntoConstraints = NO;
  self.vuRightBar.progressTintColor = PRUniqueColor();
  self.vuRightBar.trackTintColor = [UIColor tertiarySystemGroupedBackgroundColor];
  self.vuRightBar.layer.cornerRadius = 2.5;
  self.vuRightBar.clipsToBounds = YES;
  [self.vuRightBar.heightAnchor constraintEqualToConstant:5.0].active = YES;

  self.noveltyBar = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
  self.noveltyBar.translatesAutoresizingMaskIntoConstraints = NO;
  self.noveltyBar.progressTintColor = PRUniqueColor();
  self.noveltyBar.trackTintColor = [UIColor tertiarySystemGroupedBackgroundColor];
  self.noveltyBar.layer.cornerRadius = 3.0;
  self.noveltyBar.clipsToBounds = YES;
  [self.noveltyBar.heightAnchor constraintEqualToConstant:8.0].active = YES;

  self.noveltyCaption = PRMakeLabel([UIFont systemFontOfSize:13.0 weight:UIFontWeightRegular],
                                    [UIColor secondaryLabelColor]);
  self.noveltyCaption.text = @"Acoustic Novelty: --% | Monitoring live audio";

  UIStackView *transportRow = [[UIStackView alloc] init];
  transportRow.axis = UILayoutConstraintAxisHorizontal;
  transportRow.spacing = 8.0;
  transportRow.distribution = UIStackViewDistributionFillEqually;
  transportRow.alignment = UIStackViewAlignmentFill;

  self.prevButton = PRMakePillButton(@"Prev",
                                     [UIColor tertiarySystemFillColor],
                                     [UIColor labelColor]);
  [self.prevButton addTarget:self
                      action:@selector(onPrevTapped)
            forControlEvents:UIControlEventTouchUpInside];

  self.playStopButton = PRMakePillButton(@"Play", PRAccentColor(), [UIColor whiteColor]);
  self.playStopButton.titleLabel.font = [UIFont systemFontOfSize:16.0 weight:UIFontWeightBold];
  [self.playStopButton.heightAnchor constraintGreaterThanOrEqualToConstant:48.0].active = YES;
  [self.playStopButton addTarget:self
                          action:@selector(onPlayStopTapped)
                forControlEvents:UIControlEventTouchUpInside];

  self.nextButton = PRMakePillButton(@"Next",
                                     [UIColor tertiarySystemFillColor],
                                     [UIColor labelColor]);
  [self.nextButton addTarget:self
                      action:@selector(onNextTapped)
            forControlEvents:UIControlEventTouchUpInside];

  self.muteButton = PRMakePillButton(@"Mute",
                                     [UIColor tertiarySystemFillColor],
                                     [UIColor labelColor]);
  [self.muteButton addTarget:self
                       action:@selector(onMuteTapped)
             forControlEvents:UIControlEventTouchUpInside];

  [transportRow addArrangedSubview:self.prevButton];
  [transportRow addArrangedSubview:self.playStopButton];
  [transportRow addArrangedSubview:self.nextButton];
  [transportRow addArrangedSubview:self.muteButton];

  UIStackView *switchRow = [[UIStackView alloc] init];
  switchRow.axis = UILayoutConstraintAxisHorizontal;
  switchRow.spacing = 8.0;
  switchRow.distribution = UIStackViewDistributionFillEqually;

  self.shuffleButton = PRMakePillButton(@"Shuffle",
                                        [UIColor tertiarySystemFillColor],
                                        [UIColor labelColor]);
  [self.shuffleButton addTarget:self
                         action:@selector(onShuffleTapped)
               forControlEvents:UIControlEventTouchUpInside];

  self.nextUniqueButton = PRMakePillButton(@"Next Unique",
                                           [UIColor tertiarySystemFillColor],
                                           [UIColor labelColor]);
  [self.nextUniqueButton addTarget:self
                             action:@selector(onNextUniqueTapped)
                   forControlEvents:UIControlEventTouchUpInside];

  self.recordButton = PRMakePillButton(@"Record",
                                       [UIColor tertiarySystemFillColor],
                                       [UIColor labelColor]);
  [self.recordButton addTarget:self
                        action:@selector(onRecordTapped)
              forControlEvents:UIControlEventTouchUpInside];

  [switchRow addArrangedSubview:self.shuffleButton];
  [switchRow addArrangedSubview:self.nextUniqueButton];
  [switchRow addArrangedSubview:self.recordButton];

  UIStackView *actionsRow1 = [[UIStackView alloc] init];
  actionsRow1.axis = UILayoutConstraintAxisHorizontal;
  actionsRow1.spacing = 8.0;
  actionsRow1.distribution = UIStackViewDistributionFillEqually;

  self.markHeardButton = PRMakePillButton(@"Mark Heard",
                                          [UIColor tertiarySystemFillColor],
                                          [UIColor labelColor]);
  [self.markHeardButton addTarget:self
                            action:@selector(onMarkHeardTapped)
                  forControlEvents:UIControlEventTouchUpInside];

  self.pinButton = PRMakePillButton(@"Pin Track",
                                    [UIColor tertiarySystemFillColor],
                                    [UIColor labelColor]);
  [self.pinButton addTarget:self
                      action:@selector(onPinTapped)
            forControlEvents:UIControlEventTouchUpInside];

  self.speakButton = PRMakePillButton(@"Speak",
                                      [UIColor tertiarySystemFillColor],
                                      [UIColor labelColor]);
  [self.speakButton addTarget:self
                        action:@selector(onSpeakTapped)
              forControlEvents:UIControlEventTouchUpInside];

  [actionsRow1 addArrangedSubview:self.markHeardButton];
  [actionsRow1 addArrangedSubview:self.pinButton];
  [actionsRow1 addArrangedSubview:self.speakButton];

  UIStackView *actionsRow2 = [[UIStackView alloc] init];
  actionsRow2.axis = UILayoutConstraintAxisHorizontal;
  actionsRow2.spacing = 8.0;
  actionsRow2.distribution = UIStackViewDistributionFillEqually;

  self.identifyButton = PRMakePillButton(@"Identify Song",
                                         PRAccentColor(),
                                         [UIColor whiteColor]);
  [self.identifyButton addTarget:self
                           action:@selector(onIdentifyTapped)
                 forControlEvents:UIControlEventTouchUpInside];

  self.checkButton = PRMakePillButton(@"Check AI",
                                      [UIColor tertiarySystemFillColor],
                                      [UIColor labelColor]);
  [self.checkButton addTarget:self
                        action:@selector(onCheckTapped)
              forControlEvents:UIControlEventTouchUpInside];

  self.shareButton = PRMakePillButton(@"Share",
                                      [UIColor tertiarySystemFillColor],
                                      [UIColor labelColor]);
  [self.shareButton addTarget:self
                       action:@selector(onShareTapped)
             forControlEvents:UIControlEventTouchUpInside];

  self.historyButton = PRMakePillButton(@"History",
                                        [UIColor tertiarySystemFillColor],
                                        [UIColor labelColor]);
  [self.historyButton addTarget:self
                         action:@selector(onHistoryTapped)
               forControlEvents:UIControlEventTouchUpInside];

  [actionsRow2 addArrangedSubview:self.identifyButton];
  [actionsRow2 addArrangedSubview:self.checkButton];
  [actionsRow2 addArrangedSubview:self.shareButton];
  [actionsRow2 addArrangedSubview:self.historyButton];

  self.recordingNote = PRMakeLabel([UIFont systemFontOfSize:12.0 weight:UIFontWeightSemibold],
                                   [UIColor secondaryLabelColor]);
  self.recordingNote.hidden = YES;

  self.translationNote = PRMakeLabel([UIFont systemFontOfSize:13.0 weight:UIFontWeightRegular],
                                     [UIColor secondaryLabelColor]);
  self.translationNote.hidden = YES;

  self.audioIdNote = PRMakeLabel([UIFont systemFontOfSize:12.0 weight:UIFontWeightRegular],
                                 [UIColor tertiaryLabelColor]);
  self.audioIdNote.text = @"Audio ID ready";

  [stack addArrangedSubview:self.stationLabel];
  [stack addArrangedSubview:self.trackLabel];
  [stack addArrangedSubview:chipsRow];
  [stack addArrangedSubview:self.spectrumView];
  [stack addArrangedSubview:self.vuLeftBar];
  [stack addArrangedSubview:self.vuRightBar];
  [stack addArrangedSubview:self.noveltyBar];
  [stack addArrangedSubview:self.noveltyCaption];
  [stack addArrangedSubview:transportRow];
  [stack addArrangedSubview:switchRow];
  [stack addArrangedSubview:actionsRow1];
  [stack addArrangedSubview:actionsRow2];
  [stack addArrangedSubview:self.recordingNote];
  [stack addArrangedSubview:self.translationNote];
  [stack addArrangedSubview:self.audioIdNote];

  [self.contentStack addArrangedSubview:card];
}

- (void)buildUtilityCard {
  UIView *card = PRMakeCardView();
  UIStackView *stack = [[UIStackView alloc] init];
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  stack.axis = UILayoutConstraintAxisVertical;
  stack.spacing = 12.0;
  stack.alignment = UIStackViewAlignmentFill;
  [card addSubview:stack];
  [NSLayoutConstraint activateConstraints:@[
    [stack.topAnchor constraintEqualToAnchor:card.topAnchor constant:14.0],
    [stack.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-14.0],
    [stack.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16.0],
    [stack.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16.0],
  ]];

  self.volumeLabel = PRMakeLabel([UIFont systemFontOfSize:14.0 weight:UIFontWeightMedium],
                                 [UIColor secondaryLabelColor]);
  self.volumeLabel.text = @"Volume: 85%  |  Sleep Timer: Off";

  self.volumeSlider = [[UISlider alloc] init];
  self.volumeSlider.translatesAutoresizingMaskIntoConstraints = NO;
  self.volumeSlider.minimumValue = 0.0;
  self.volumeSlider.maximumValue = 1.0;
  self.volumeSlider.value = 0.85;
  self.volumeSlider.continuous = YES;
  self.volumeSlider.minimumTrackTintColor = PRAccentColor();
  [self.volumeSlider addTarget:self
                        action:@selector(onVolumeChanged:)
              forControlEvents:UIControlEventValueChanged];
  [self.volumeSlider addTarget:self
                        action:@selector(onVolumeTouchDown:)
              forControlEvents:UIControlEventTouchDown];
  [self.volumeSlider addTarget:self
                        action:@selector(onVolumeTouchUp:)
              forControlEvents:(UIControlEventTouchUpInside | UIControlEventTouchUpOutside |
                               UIControlEventTouchCancel)];

  UILabel *sleepHeading = PRMakeLabel([UIFont systemFontOfSize:14.0 weight:UIFontWeightMedium],
                                      [UIColor secondaryLabelColor]);
  sleepHeading.text = @"Sleep Timer";

  UIStackView *sleepRow = [[UIStackView alloc] init];
  sleepRow.axis = UILayoutConstraintAxisHorizontal;
  sleepRow.spacing = 8.0;
  sleepRow.distribution = UIStackViewDistributionFillEqually;

  self.sleepOffButton = PRMakePillButton(@"Off", [UIColor tertiarySystemFillColor],
                                         [UIColor labelColor]);
  [self.sleepOffButton addTarget:self
                          action:@selector(onSleepOffTapped)
                forControlEvents:UIControlEventTouchUpInside];

  self.sleep15Button = PRMakePillButton(@"15m", [UIColor tertiarySystemFillColor],
                                        [UIColor labelColor]);
  [self.sleep15Button addTarget:self
                         action:@selector(onSleep15Tapped)
               forControlEvents:UIControlEventTouchUpInside];

  self.sleep30Button = PRMakePillButton(@"30m", [UIColor tertiarySystemFillColor],
                                        [UIColor labelColor]);
  [self.sleep30Button addTarget:self
                         action:@selector(onSleep30Tapped)
               forControlEvents:UIControlEventTouchUpInside];

  self.sleep60Button = PRMakePillButton(@"60m", [UIColor tertiarySystemFillColor],
                                        [UIColor labelColor]);
  [self.sleep60Button addTarget:self
                         action:@selector(onSleep60Tapped)
               forControlEvents:UIControlEventTouchUpInside];

  self.sleepCustomButton = PRMakePillButton(@"Custom", [UIColor tertiarySystemFillColor],
                                            [UIColor labelColor]);
  [self.sleepCustomButton addTarget:self
                             action:@selector(onSleepCustomTapped)
                   forControlEvents:UIControlEventTouchUpInside];

  [sleepRow addArrangedSubview:self.sleepOffButton];
  [sleepRow addArrangedSubview:self.sleep15Button];
  [sleepRow addArrangedSubview:self.sleep30Button];
  [sleepRow addArrangedSubview:self.sleep60Button];
  [sleepRow addArrangedSubview:self.sleepCustomButton];

  [stack addArrangedSubview:self.volumeLabel];
  [stack addArrangedSubview:self.volumeSlider];
  [stack addArrangedSubview:sleepHeading];
  [stack addArrangedSubview:sleepRow];

  [self.contentStack addArrangedSubview:card];
}

- (void)buildToastBanner {
  self.toastLabel = PRMakeLabel([UIFont systemFontOfSize:13.0 weight:UIFontWeightSemibold],
                                [UIColor whiteColor]);
  self.toastLabel.textAlignment = NSTextAlignmentCenter;
  self.toastLabel.backgroundColor = [[UIColor blackColor] colorWithAlphaComponent:0.82];
  self.toastLabel.layer.cornerRadius = 14.0;
  self.toastLabel.layer.masksToBounds = YES;
  self.toastLabel.alpha = 0.0;
  self.toastLabel.numberOfLines = 2;
  [self.contentStack addArrangedSubview:self.toastLabel];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  self.statusPill.layer.cornerRadius = MIN(14.0, CGRectGetHeight(self.statusPill.bounds) * 0.5);
}

- (void)applyState:(NSDictionary *)state {
  self.latestState = state;
  BOOL alarmRinging = [state[@"alarm_ringing"] isKindOfClass:[NSNumber class]] &&
                      [state[@"alarm_ringing"] boolValue];
  self.alarmBannerView.hidden = !alarmRinging;
  if (alarmRinging) {
    NSString *lbl = [state[@"active_alarm_label"] isKindOfClass:[NSString class]]
                        ? state[@"active_alarm_label"]
                        : @"";
    self.alarmBannerLabel.text = lbl.length > 0
                                     ? [NSString stringWithFormat:@"Alarm: %@", lbl]
                                     : @"Radio Alarm Ringing";
  }
  NSString *playbackState = state[@"playback_state"] ?: @"stopped";
  NSString *playbackDetail = state[@"playback_detail"] ?: @"";
  NSString *codec = state[@"codec"] ?: @"unknown";
  NSDictionary *station = [state[@"current_station"] isKindOfClass:[NSDictionary class]]
                              ? state[@"current_station"]
                              : nil;
  NSDictionary *track = [state[@"current_track"] isKindOfClass:[NSDictionary class]]
                            ? state[@"current_track"]
                            : nil;
  NSDictionary *settings = [state[@"settings"] isKindOfClass:[NSDictionary class]]
                               ? state[@"settings"]
                               : nil;
  NSDictionary *audioSettings = [settings[@"audio"] isKindOfClass:[NSDictionary class]]
                                    ? settings[@"audio"]
                                    : nil;

  BOOL playing = [playbackState isEqualToString:@"playing"];
  BOOL active = playing || [playbackState isEqualToString:@"connecting"] ||
                [playbackState isEqualToString:@"buffering"];

  NSString *pillText = [NSString stringWithFormat:@"%@", [playbackState uppercaseString]];
  self.statusPill.text = [NSString stringWithFormat:@"  %@  ", pillText];
  if ([playbackState isEqualToString:@"playing"]) {
    self.statusPill.backgroundColor = PRUniqueColor();
    self.statusPill.textColor = [UIColor whiteColor];
  } else if ([playbackState isEqualToString:@"error"]) {
    self.statusPill.backgroundColor = [UIColor systemRedColor];
    self.statusPill.textColor = [UIColor whiteColor];
  } else if (active) {
    self.statusPill.backgroundColor = PRWarningColor();
    self.statusPill.textColor = [UIColor whiteColor];
  } else {
    self.statusPill.backgroundColor = PRCardBackgroundColor();
    self.statusPill.textColor = [UIColor secondaryLabelColor];
  }

  if (station) {
    self.stationLabel.text = station[@"name"] ?: @"Unknown Station";
    NSString *streamURL = station[@"stream_url"] ?: @"";
    NSString *rawTitle = track[@"raw_title"] ?: @"";
    if (rawTitle.length > 0) {
      self.trackLabel.text = rawTitle;
    } else if (playbackDetail.length > 0 && !playing) {
      self.trackLabel.text = playbackDetail;
    } else {
      self.trackLabel.text = streamURL;
    }
    NSString *country = station[@"country"] ?: @"";
    NSString *codecStr = station[@"codec"] ?: @"";
    NSString *codecDisplay = codecStr.length > 0 ? codecStr : [codec uppercaseString];
    NSNumber *bitrate = [station[@"bitrate"] isKindOfClass:[NSNumber class]] ? station[@"bitrate"] : @0;
    NSString *codecLine = [NSString stringWithFormat:@" %@ %@ kbps%@ ",
                                                     codecDisplay,
                                                     bitrate,
                                                     country.length > 0
                                                         ? [NSString stringWithFormat:@" • %@", country]
                                                         : @""];
    self.codecPill.text = codecLine;
  } else {
    self.stationLabel.text = @"Select a station to listen";
    self.trackLabel.text = playbackDetail.length > 0 ? playbackDetail : @"Open Favorites or Explore";
    self.codecPill.text = @"  Idle  ";
  }

  double novelty = [state[@"novelty_score"] isKindOfClass:[NSNumber class]]
                       ? [state[@"novelty_score"] doubleValue]
                       : 0.0;
  NSString *heuristic = state[@"heuristic_type"] ?: @"unknown";
  int pct = (int)lround(novelty * 100.0);
  self.noveltyBar.progress = (float)novelty;
  BOOL isUnique = (novelty >= 0.68);
  self.noveltyBar.progressTintColor = isUnique ? PRUniqueColor() : PRWarningColor();
  self.noveltyPill.text = [NSString stringWithFormat:@"  %@ %d%%  ",
                                                     isUnique ? @"Unique" : @"Repeat", pct];
  self.noveltyPill.backgroundColor = isUnique ? PRUniqueColor() : PRWarningColor();
  self.noveltyPill.textColor = [UIColor whiteColor];

  NSDictionary *lastDecision = [state[@"last_decision"] isKindOfClass:[NSDictionary class]]
                                   ? state[@"last_decision"]
                                   : nil;
  NSString *reason = [lastDecision[@"reason"] isKindOfClass:[NSString class]]
                         ? lastDecision[@"reason"]
                         : @"Monitoring live audio";
  if (reason.length == 0) reason = @"Monitoring live audio";
  self.noveltyCaption.text = [NSString stringWithFormat:@"Acoustic Novelty: %d%% • %@ • Decision: %@",
                                                        pct, heuristic, reason];

  NSArray<NSNumber *> *bars = [state[@"spectrum_bars"] isKindOfClass:[NSArray class]]
                                  ? state[@"spectrum_bars"]
                                  : @[];
  BOOL showViz = YES;
  if (settings && [settings[@"appearance"] isKindOfClass:[NSDictionary class]]) {
    NSDictionary *app = settings[@"appearance"];
    if ([app[@"show_visualizer"] isKindOfClass:[NSNumber class]]) {
      showViz = [app[@"show_visualizer"] boolValue];
    }
  }
  [self.spectrumView setBarsArray:bars active:(playing && showViz)];
  float lvlL = [state[@"audio_level_l"] isKindOfClass:[NSNumber class]]
                   ? [state[@"audio_level_l"] floatValue]
                   : 0.0f;
  float lvlR = [state[@"audio_level_r"] isKindOfClass:[NSNumber class]]
                   ? [state[@"audio_level_r"] floatValue]
                   : 0.0f;
  self.vuLeftBar.progress = playing ? MAX(0.0f, MIN(1.0f, lvlL)) : 0.0f;
  self.vuRightBar.progress = playing ? MAX(0.0f, MIN(1.0f, lvlR)) : 0.0f;

  [self.playStopButton setTitle:(active ? @"Stop" : @"Play") forState:UIControlStateNormal];

  BOOL muted = [state[@"muted"] isKindOfClass:[NSNumber class]] &&
               [state[@"muted"] boolValue];
  [self.muteButton setTitle:(muted ? @"Unmute" : @"Mute") forState:UIControlStateNormal];
  self.muteButton.backgroundColor =
      muted ? [UIColor systemOrangeColor] : [UIColor tertiarySystemFillColor];
  [self.muteButton setTitleColor:(muted ? [UIColor whiteColor] : [UIColor labelColor])
                        forState:UIControlStateNormal];

  BOOL pinned = [state[@"track_pinned"] isKindOfClass:[NSNumber class]] &&
                [state[@"track_pinned"] boolValue];
  [self.pinButton setTitle:(pinned ? @"Pinned" : @"Pin Track") forState:UIControlStateNormal];
  self.pinButton.backgroundColor =
      pinned ? [PRAccentColor() colorWithAlphaComponent:0.22] : [UIColor tertiarySystemFillColor];

  BOOL marked = [state[@"track_marked_heard"] isKindOfClass:[NSNumber class]] &&
                [state[@"track_marked_heard"] boolValue];
  [self.markHeardButton setTitle:(marked ? @"Marked" : @"Mark Heard")
                        forState:UIControlStateNormal];
  self.markHeardButton.backgroundColor =
      marked ? [PRAccentColor() colorWithAlphaComponent:0.22] : [UIColor tertiarySystemFillColor];

  BOOL identifying = [state[@"audio_id_in_flight"] isKindOfClass:[NSNumber class]] &&
                     [state[@"audio_id_in_flight"] boolValue];
  [self.identifyButton setTitle:(identifying ? @"Identifying..." : @"Identify Song")
                       forState:UIControlStateNormal];
  BOOL checkingAI = [state[@"llm_check_in_flight"] isKindOfClass:[NSNumber class]] &&
                    [state[@"llm_check_in_flight"] boolValue];
  [self.checkButton setTitle:(checkingAI ? @"Checking..." : @"Check AI")
                    forState:UIControlStateNormal];

  BOOL recording = [state[@"recording_active"] isKindOfClass:[NSNumber class]] &&
                   [state[@"recording_active"] boolValue];
  NSInteger recSec = [state[@"recording_elapsed_sec"] isKindOfClass:[NSNumber class]]
                         ? [state[@"recording_elapsed_sec"] integerValue]
                         : 0;
  [self.recordButton setTitle:(recording
                                   ? [NSString stringWithFormat:@"Stop %02ld:%02ld",
                                                                (long)(recSec / 60),
                                                                (long)(recSec % 60)]
                                   : @"Record")
                     forState:UIControlStateNormal];
  self.recordButton.backgroundColor =
      recording ? [UIColor systemRedColor] : [UIColor tertiarySystemFillColor];
  [self.recordButton setTitleColor:(recording ? [UIColor whiteColor] : [UIColor labelColor])
                          forState:UIControlStateNormal];

  NSString *recStatus = [state[@"recording_status"] isKindOfClass:[NSString class]]
                            ? state[@"recording_status"]
                            : @"";
  self.recordingNote.hidden = (recStatus.length == 0);
  self.recordingNote.text = recStatus;
  self.recordingNote.textColor = recording ? [UIColor systemRedColor] : [UIColor secondaryLabelColor];

  NSMutableArray<NSString *> *trLines = [NSMutableArray array];
  NSString *trStation = [state[@"translated_station_name"] isKindOfClass:[NSString class]]
                            ? state[@"translated_station_name"]
                            : @"";
  NSString *trTrack = [state[@"translated_track_title"] isKindOfClass:[NSString class]]
                          ? state[@"translated_track_title"]
                          : @"";
  NSString *trSpeech = [state[@"stream_transcript"] isKindOfClass:[NSString class]]
                           ? state[@"stream_transcript"]
                           : @"";
  NSString *trStream = [state[@"stream_translation"] isKindOfClass:[NSString class]]
                           ? state[@"stream_translation"]
                           : @"";
  NSString *trStatus = [state[@"translation_status"] isKindOfClass:[NSString class]]
                           ? state[@"translation_status"]
                           : @"";
  NSString *trMetaStatus = [state[@"metadata_translation_status"] isKindOfClass:[NSString class]]
                               ? state[@"metadata_translation_status"]
                               : @"";
  NSDictionary *trSettings = [settings[@"translation"] isKindOfClass:[NSDictionary class]]
                                 ? settings[@"translation"]
                                 : nil;
  BOOL showOriginal = ![trSettings[@"show_original"] isKindOfClass:[NSNumber class]] ||
                      [trSettings[@"show_original"] boolValue];
  if (trStation.length > 0) [trLines addObject:[NSString stringWithFormat:@"Station: %@", trStation]];
  if (trTrack.length > 0) [trLines addObject:[NSString stringWithFormat:@"Track: %@", trTrack]];
  if (trSpeech.length > 0 && showOriginal) {
    [trLines addObject:[NSString stringWithFormat:@"Speech: %@", trSpeech]];
  }
  if (trStream.length > 0) [trLines addObject:[NSString stringWithFormat:@"Translated: %@", trStream]];
  if (trStatus.length > 0 && ![trStatus isEqualToString:@"Stopped"]) {
    [trLines addObject:trStatus];
  } else if (trMetaStatus.length > 0 && trStation.length == 0 && trTrack.length == 0) {
    [trLines addObject:trMetaStatus];
  }
  self.translationNote.hidden = (trLines.count == 0);
  self.translationNote.text = [trLines componentsJoinedByString:@"\n"];
  BOOL trInFlight = [state[@"translation_in_flight"] isKindOfClass:[NSNumber class]] &&
                    [state[@"translation_in_flight"] boolValue];
  self.translationNote.textColor = trInFlight ? PRAccentColor() : [UIColor secondaryLabelColor];

  NSString *audioIdStatus = [state[@"audio_id_status"] isKindOfClass:[NSString class]]
                                ? state[@"audio_id_status"]
                                : @"";
  NSDictionary *lastAudioId = [state[@"last_audio_id"] isKindOfClass:[NSDictionary class]]
                                  ? state[@"last_audio_id"]
                                  : nil;
  if (identifying) {
    self.audioIdNote.text = @"Audio identification in progress...";
    self.audioIdNote.textColor = [UIColor secondaryLabelColor];
  } else if (audioIdStatus.length > 0 && lastAudioId == nil) {
    self.audioIdNote.text = audioIdStatus;
    self.audioIdNote.textColor = [UIColor secondaryLabelColor];
  } else if (lastAudioId) {
    BOOL matched = [lastAudioId[@"matched"] isKindOfClass:[NSNumber class]] &&
                   [lastAudioId[@"matched"] boolValue];
    NSString *artist = [lastAudioId[@"artist"] isKindOfClass:[NSString class]]
                           ? lastAudioId[@"artist"]
                           : @"";
    NSString *title = [lastAudioId[@"title"] isKindOfClass:[NSString class]]
                          ? lastAudioId[@"title"]
                          : @"";
    NSString *err = [lastAudioId[@"error"] isKindOfClass:[NSString class]]
                        ? lastAudioId[@"error"]
                        : @"";
    if (matched) {
      self.audioIdNote.text = artist.length > 0
                                  ? [NSString stringWithFormat:@"Identified: %@ - %@", artist, title]
                                  : [NSString stringWithFormat:@"Identified: %@", title];
      self.audioIdNote.textColor = PRUniqueColor();
    } else if (err.length > 0) {
      self.audioIdNote.text = [NSString stringWithFormat:@"Audio ID error: %@", err];
      self.audioIdNote.textColor = [UIColor systemRedColor];
    } else {
      self.audioIdNote.text = @"No matching track found";
      self.audioIdNote.textColor = [UIColor tertiaryLabelColor];
    }
  } else {
    self.audioIdNote.text = @"Audio ID ready (configure provider in Settings)";
    self.audioIdNote.textColor = [UIColor tertiaryLabelColor];
  }

  double volume = [state[@"volume"] isKindOfClass:[NSNumber class]]
                      ? [state[@"volume"] doubleValue]
                      : 0.85;
  NSInteger sleepSec = [state[@"sleep_remaining_sec"] isKindOfClass:[NSNumber class]]
                           ? [state[@"sleep_remaining_sec"] integerValue]
                           : 0;
  self.sleepRemainingSec = sleepSec;
  NSString *sleepStr = sleepSec > 0
                           ? [NSString stringWithFormat:@"%ldm %lds",
                                                        (long)(sleepSec / 60),
                                                        (long)(sleepSec % 60)]
                           : @"Off";
  float stateVolume = MAX(0.0f, MIN(1.0f, (float)volume));
  float displayVolume = self.sliderDragging ? self.volumeSlider.value : stateVolume;
  self.volumeLabel.text = [NSString stringWithFormat:@"App Volume: %d%%  •  Sleep Timer: %@",
                                                     (int)lround(displayVolume * 100.0), sleepStr];
  if (!self.sliderDragging) {
    self.volumeSlider.value = displayVolume;
  }

  UIColor *activeSleepBg = [PRAccentColor() colorWithAlphaComponent:0.22];
  UIColor *idleSleepBg = [UIColor tertiarySystemFillColor];
  self.sleepOffButton.backgroundColor = (sleepSec == 0) ? activeSleepBg : idleSleepBg;
  BOOL is15 = (sleepSec > 14 * 60 && sleepSec <= 15 * 60);
  BOOL is30 = (sleepSec > 29 * 60 && sleepSec <= 30 * 60);
  BOOL is60 = (sleepSec > 59 * 60 && sleepSec <= 60 * 60);
  self.sleep15Button.backgroundColor = is15 ? activeSleepBg : idleSleepBg;
  self.sleep30Button.backgroundColor = is30 ? activeSleepBg : idleSleepBg;
  self.sleep60Button.backgroundColor = is60 ? activeSleepBg : idleSleepBg;
  (void)audioSettings;

  NSString *toast = [state[@"toast_message"] isKindOfClass:[NSString class]]
                        ? state[@"toast_message"]
                        : @"";
  if (![toast isEqualToString:self.lastToast ?: @""]) {
    self.lastToast = toast;
    if (toast.length > 0) {
      self.toastLabel.text = [NSString stringWithFormat:@"  %@  ", toast];
      [UIView animateWithDuration:0.2
                       animations:^{
                         self.toastLabel.alpha = 1.0;
                       }];
    } else {
      [UIView animateWithDuration:0.3
                       animations:^{
                         self.toastLabel.alpha = 0.0;
                       }];
    }
  }
}

- (void)onPrevTapped {
  pradio_ios_previous_station();
}

- (void)onPlayStopTapped {
  pradio_ios_toggle_play_stop();
}

- (void)onNextTapped {
  pradio_ios_next_station();
}

- (void)onShuffleTapped {
  pradio_ios_shuffle_station();
}

- (void)onNextUniqueTapped {
  pradio_ios_next_unique();
}

- (void)onRecordTapped {
  pradio_ios_toggle_recording();
}

- (void)onMuteTapped {
  pradio_ios_toggle_mute();
}

- (void)onMarkHeardTapped {
  pradio_ios_mark_heard();
}

- (void)onPinTapped {
  pradio_ios_toggle_pin();
}

- (void)onSpeakTapped {
  pradio_ios_announce_now();
}

- (void)onIdentifyTapped {
  pradio_ios_identify_track();
}

- (void)onCheckTapped {
  pradio_ios_check_uniqueness_now();
}

- (void)onSnoozeAlarmTapped {
  pradio_ios_snooze_alarm();
}

- (void)onDismissAlarmTapped {
  pradio_ios_dismiss_alarm();
}

- (void)onShareTapped {
  NSDictionary *station = [self.latestState[@"current_station"] isKindOfClass:[NSDictionary class]]
                              ? self.latestState[@"current_station"]
                              : nil;
  NSDictionary *track = [self.latestState[@"current_track"] isKindOfClass:[NSDictionary class]]
                            ? self.latestState[@"current_track"]
                            : nil;
  if (!station) return;
  NSString *sname = station[@"name"] ?: @"Progressive Radio";
  NSString *title = [track[@"raw_title"] isKindOfClass:[NSString class]] ? track[@"raw_title"] : @"";
  NSString *url = [station[@"stream_url"] isKindOfClass:[NSString class]] ? station[@"stream_url"] : @"";
  NSMutableString *text = [NSMutableString stringWithString:sname];
  if (title.length > 0) [text appendFormat:@" — %@", title];
  if (url.length > 0) [text appendFormat:@" (%@)", url];
  UIActivityViewController *vc = [[UIActivityViewController alloc] initWithActivityItems:@[ text ]
                                                                   applicationActivities:nil];
  if (vc.popoverPresentationController) {
    vc.popoverPresentationController.sourceView = self.shareButton;
    vc.popoverPresentationController.sourceRect = self.shareButton.bounds;
  }
  [self presentViewController:vc animated:YES completion:nil];
}

- (void)onHistoryTapped {
  NSArray *hist = [self.latestState[@"history"] isKindOfClass:[NSArray class]]
                      ? self.latestState[@"history"]
                      : @[];
  UIAlertController *sheet =
      [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Track History (%lu)", (unsigned long)hist.count]
                                          message:hist.count == 0 ? @"No tracks logged yet." : @"Tap a track to replay its station"
                                   preferredStyle:UIAlertControllerStyleActionSheet];
  NSInteger limit = MIN((NSInteger)hist.count, 10);
  for (NSInteger i = 0; i < limit; i++) {
    NSDictionary *entry = hist[(NSUInteger)(hist.count - 1 - (NSUInteger)i)];
    NSString *title = entry[@"track_title"] ?: entry[@"station_name"] ?: @"Track";
    NSString *sname = entry[@"station_name"] ?: @"";
    long long ts = [entry[@"played_epoch_ms"] isKindOfClass:[NSNumber class]]
                       ? [entry[@"played_epoch_ms"] longLongValue]
                       : 0;
    NSString *label = sname.length > 0 ? [NSString stringWithFormat:@"%@ (%@)", title, sname] : title;
    [sheet addAction:[UIAlertAction actionWithTitle:label
                                              style:UIAlertActionStyleDefault
                                            handler:^(UIAlertAction *action) {
                                              (void)action;
                                              pradio_ios_replay_history_entry(ts);
                                            }]];
  }
  if (hist.count > 0) {
    [sheet addAction:[UIAlertAction actionWithTitle:@"Clear History"
                                              style:UIAlertActionStyleDestructive
                                            handler:^(UIAlertAction *action) {
                                              (void)action;
                                              pradio_ios_clear_track_history();
                                            }]];
  }
  [sheet addAction:[UIAlertAction actionWithTitle:@"Close" style:UIAlertActionStyleCancel handler:nil]];
  if (sheet.popoverPresentationController) {
    sheet.popoverPresentationController.sourceView = self.historyButton;
    sheet.popoverPresentationController.sourceRect = self.historyButton.bounds;
  }
  [self presentViewController:sheet animated:YES completion:nil];
}

- (void)onVolumeTouchDown:(UISlider *)sender {
  (void)sender;
  self.sliderDragging = YES;
}

- (void)onVolumeTouchUp:(UISlider *)sender {
  self.sliderDragging = NO;
  pradio_ios_set_volume((double)sender.value);
  [self updateVolumeUI:(float)sender.value];
}

- (void)onVolumeChanged:(UISlider *)sender {
  pradio_ios_set_volume((double)sender.value);
  NSInteger sleepSec = self.sleepRemainingSec;
  NSString *sleepStr = sleepSec > 0
                           ? [NSString stringWithFormat:@"%ldm %lds",
                                                        (long)(sleepSec / 60),
                                                        (long)(sleepSec % 60)]
                           : @"Off";
  self.volumeLabel.text = [NSString stringWithFormat:@"App Volume: %d%%  •  Sleep Timer: %@",
                                                     (int)lround((double)sender.value * 100.0),
                                                     sleepStr];
}

- (void)onSleepOffTapped {
  pradio_ios_set_sleep_timer_minutes(0);
}

- (void)onSleep15Tapped {
  pradio_ios_set_sleep_timer_minutes(15);
}

- (void)onSleep30Tapped {
  pradio_ios_set_sleep_timer_minutes(30);
}

- (void)onSleep60Tapped {
  pradio_ios_set_sleep_timer_minutes(60);
}

- (void)onSleepCustomTapped {
  PRSleepTimerPickerViewController *picker =
      [[PRSleepTimerPickerViewController alloc] initWithInitialRemainingSec:self.sleepRemainingSec];
  [self presentViewController:picker animated:YES completion:nil];
}

@end

#pragma mark - Favorites View Controller

@interface PRFavoritesViewController : PRStateViewController <UITableViewDataSource, UITableViewDelegate, UISearchBarDelegate>
@property(nonatomic, strong) UILabel *subtitleLabel;
@property(nonatomic, strong) UIScrollView *foldersScroll;
@property(nonatomic, strong) UIStackView *foldersStack;
@property(nonatomic, strong) UIButton *useSwitchFolderButton;
@property(nonatomic, strong) UISearchBar *filterSearchBar;
@property(nonatomic, strong) UITableView *tableView;
@property(nonatomic, strong) UILabel *emptyLabel;
@property(nonatomic, strong) NSArray<NSDictionary *> *folders;
@property(nonatomic, strong) NSArray<NSDictionary *> *savedStations;
@property(nonatomic, strong) NSArray<NSDictionary *> *recentStations;
@property(nonatomic, copy) NSString *filterQuery;
@property(nonatomic, copy) NSString *selectedFolderId;
@property(nonatomic, copy) NSString *activeSwitchFolderId;
@property(nonatomic, strong) NSArray<NSDictionary *> *displayStations;
@property(nonatomic, copy) NSString *currentStationId;
@property(nonatomic, copy) NSString *playbackState;
@end

@implementation PRFavoritesViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = @"Favorites";
  self.view.backgroundColor = PRGroupedBackgroundColor();

  self.subtitleLabel = PRMakeLabel([UIFont systemFontOfSize:13.0 weight:UIFontWeightRegular],
                                   [UIColor secondaryLabelColor]);
  self.subtitleLabel.text = @"Smart Switch watches: Favorites";
  [self.view addSubview:self.subtitleLabel];

  self.foldersScroll = [[UIScrollView alloc] init];
  self.foldersScroll.translatesAutoresizingMaskIntoConstraints = NO;
  self.foldersScroll.showsHorizontalScrollIndicator = NO;
  [self.view addSubview:self.foldersScroll];

  self.foldersStack = [[UIStackView alloc] init];
  self.foldersStack.translatesAutoresizingMaskIntoConstraints = NO;
  self.foldersStack.axis = UILayoutConstraintAxisHorizontal;
  self.foldersStack.spacing = 8.0;
  self.foldersStack.alignment = UIStackViewAlignmentCenter;
  [self.foldersScroll addSubview:self.foldersStack];

  UIStackView *actionsRow = [[UIStackView alloc] init];
  actionsRow.translatesAutoresizingMaskIntoConstraints = NO;
  actionsRow.axis = UILayoutConstraintAxisHorizontal;
  actionsRow.spacing = 8.0;
  actionsRow.distribution = UIStackViewDistributionFillEqually;

  UIButton *newFolderBtn = PRMakePillButton(@"Folder...", [UIColor tertiarySystemFillColor],
                                            [UIColor labelColor]);
  [newFolderBtn addTarget:self
                   action:@selector(onFolderMenuTapped)
         forControlEvents:UIControlEventTouchUpInside];

  UIButton *addStreamBtn = PRMakePillButton(@"+ Stream", [UIColor tertiarySystemFillColor],
                                            [UIColor labelColor]);
  [addStreamBtn addTarget:self
                   action:@selector(onAddStreamTapped)
         forControlEvents:UIControlEventTouchUpInside];

  self.useSwitchFolderButton = PRMakePillButton(@"Use for Auto-Switch", PRAccentColor(),
                                                [UIColor whiteColor]);
  [self.useSwitchFolderButton addTarget:self
                                 action:@selector(onUseSwitchFolderTapped)
                       forControlEvents:UIControlEventTouchUpInside];

  [actionsRow addArrangedSubview:newFolderBtn];
  [actionsRow addArrangedSubview:addStreamBtn];
  [actionsRow addArrangedSubview:self.useSwitchFolderButton];
  [self.view addSubview:actionsRow];

  self.filterSearchBar = [[UISearchBar alloc] init];
  self.filterSearchBar.translatesAutoresizingMaskIntoConstraints = NO;
  self.filterSearchBar.searchBarStyle = UISearchBarStyleMinimal;
  self.filterSearchBar.placeholder = @"Filter library (name, genre, country, URL)";
  self.filterSearchBar.delegate = self;
  [self.view addSubview:self.filterSearchBar];

  self.tableView = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStyleInsetGrouped];
  self.tableView.translatesAutoresizingMaskIntoConstraints = NO;
  self.tableView.dataSource = self;
  self.tableView.delegate = self;
  self.tableView.rowHeight = UITableViewAutomaticDimension;
  self.tableView.estimatedRowHeight = 64.0;
  [self.view addSubview:self.tableView];

  self.emptyLabel = PRMakeLabel([UIFont systemFontOfSize:15.0 weight:UIFontWeightRegular],
                                [UIColor secondaryLabelColor]);
  self.emptyLabel.text = @"No stations in this folder yet.";
  self.emptyLabel.textAlignment = NSTextAlignmentCenter;
  self.emptyLabel.hidden = YES;
  [self.view addSubview:self.emptyLabel];

  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [self.subtitleLabel.topAnchor constraintEqualToAnchor:safe.topAnchor constant:10.0],
    [self.subtitleLabel.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:20.0],
    [self.subtitleLabel.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-20.0],

    [self.foldersScroll.topAnchor constraintEqualToAnchor:self.subtitleLabel.bottomAnchor constant:10.0],
    [self.foldersScroll.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.foldersScroll.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
    [self.foldersScroll.heightAnchor constraintEqualToConstant:44.0],

    [self.foldersStack.topAnchor constraintEqualToAnchor:self.foldersScroll.contentLayoutGuide.topAnchor],
    [self.foldersStack.bottomAnchor constraintEqualToAnchor:self.foldersScroll.contentLayoutGuide.bottomAnchor],
    [self.foldersStack.leadingAnchor constraintEqualToAnchor:self.foldersScroll.contentLayoutGuide.leadingAnchor constant:16.0],
    [self.foldersStack.trailingAnchor constraintEqualToAnchor:self.foldersScroll.contentLayoutGuide.trailingAnchor constant:-16.0],
    [self.foldersStack.heightAnchor constraintEqualToAnchor:self.foldersScroll.frameLayoutGuide.heightAnchor],

    [actionsRow.topAnchor constraintEqualToAnchor:self.foldersScroll.bottomAnchor constant:10.0],
    [actionsRow.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:16.0],
    [actionsRow.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-16.0],

    [self.filterSearchBar.topAnchor constraintEqualToAnchor:actionsRow.bottomAnchor constant:4.0],
    [self.filterSearchBar.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:8.0],
    [self.filterSearchBar.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-8.0],

    [self.tableView.topAnchor constraintEqualToAnchor:self.filterSearchBar.bottomAnchor constant:2.0],
    [self.tableView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.tableView.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
    [self.tableView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],

    [self.emptyLabel.centerXAnchor constraintEqualToAnchor:self.tableView.centerXAnchor],
    [self.emptyLabel.centerYAnchor constraintEqualToAnchor:self.tableView.centerYAnchor],
    [self.emptyLabel.leadingAnchor constraintGreaterThanOrEqualToAnchor:safe.leadingAnchor constant:24.0],
    [self.emptyLabel.trailingAnchor constraintLessThanOrEqualToAnchor:safe.trailingAnchor constant:-24.0],
  ]];
}

- (void)applyState:(NSDictionary *)state {
  NSArray *folders = [state[@"folders"] isKindOfClass:[NSArray class]] ? state[@"folders"] : @[];
  NSArray *saved = [state[@"saved_stations"] isKindOfClass:[NSArray class]] ? state[@"saved_stations"] : @[];
  NSArray *recent = [state[@"recent_stations"] isKindOfClass:[NSArray class]] ? state[@"recent_stations"] : @[];
  NSString *selected = [state[@"selected_folder_id"] isKindOfClass:[NSString class]]
                           ? state[@"selected_folder_id"]
                           : @"default";
  NSDictionary *settings = [state[@"settings"] isKindOfClass:[NSDictionary class]]
                               ? state[@"settings"]
                               : nil;
  NSDictionary *uniq = [settings[@"uniqueness"] isKindOfClass:[NSDictionary class]]
                           ? settings[@"uniqueness"]
                           : nil;
  NSString *activeSwitch = [uniq[@"active_folder_id"] isKindOfClass:[NSString class]]
                               ? uniq[@"active_folder_id"]
                               : @"default";

  BOOL foldersChanged = ![self.selectedFolderId isEqualToString:selected] ||
                        ![self.activeSwitchFolderId isEqualToString:activeSwitch] ||
                        self.foldersStack.arrangedSubviews.count == 0 ||
                        self.folders.count != folders.count ||
                        ![self lastFoldersSnapshotEqual:folders];

  BOOL recentChanged = (self.recentStations.count != recent.count);
  if (!recentChanged) {
    for (NSUInteger i = 0; i < recent.count; i++) {
      if (![recent[i][@"id"] isEqual:self.recentStations[i][@"id"]]) {
        recentChanged = YES;
        break;
      }
    }
  }
  self.folders = folders;
  self.savedStations = saved;
  self.recentStations = recent;
  self.selectedFolderId = selected;
  self.activeSwitchFolderId = activeSwitch;

  NSDictionary *curStation = [state[@"current_station"] isKindOfClass:[NSDictionary class]]
                                 ? state[@"current_station"]
                                 : nil;
  NSString *prevStationId = self.currentStationId ?: @"";
  NSString *curStationId = [curStation[@"id"] isKindOfClass:[NSString class]] ? curStation[@"id"] : @"";
  NSString *prevState = self.playbackState ?: @"";
  NSString *curState = [state[@"playback_state"] isKindOfClass:[NSString class]]
                           ? state[@"playback_state"]
                           : @"stopped";
  self.currentStationId = curStationId;
  self.playbackState = curState;

  NSString *switchFolderName = activeSwitch;
  for (NSDictionary *f in folders) {
    if ([f[@"id"] isEqual:activeSwitch]) {
      switchFolderName = f[@"name"] ?: activeSwitch;
      break;
    }
  }
  self.subtitleLabel.text = [NSString stringWithFormat:@"Smart Switch watches: %@", switchFolderName];

  BOOL isCurrentActiveSwitch = [activeSwitch isEqualToString:selected];
  [self.useSwitchFolderButton
      setTitle:(isCurrentActiveSwitch ? @"Active Smart Switch Folder" : @"Use for Auto-Switch")
      forState:UIControlStateNormal];
  self.useSwitchFolderButton.backgroundColor =
      isCurrentActiveSwitch ? PRUniqueColor() : PRAccentColor();

  // Filter stations: when search query is non-empty, search across the entire
  // saved library; otherwise display stations in the selected folder.
  NSMutableArray<NSDictionary *> *shown = [NSMutableArray array];
  NSString *q = [[self.filterQuery ?: @"" stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]
      lowercaseString];
  if (q.length > 0) {
    NSArray<NSString *> *tokens =
        [q componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    for (NSDictionary *st in saved) {
      NSString *name = [st[@"name"] isKindOfClass:[NSString class]] ? st[@"name"] : @"";
      NSString *country = [st[@"country"] isKindOfClass:[NSString class]] ? st[@"country"] : @"";
      NSString *codec = [st[@"codec"] isKindOfClass:[NSString class]] ? st[@"codec"] : @"";
      NSString *url = [st[@"stream_url"] isKindOfClass:[NSString class]] ? st[@"stream_url"] : @"";
      NSString *hay = [[NSString stringWithFormat:@"%@ %@ %@ %@", name, country, codec, url] lowercaseString];
      BOOL matched = YES;
      for (NSString *tok in tokens) {
        if (tok.length == 0) continue;
        if ([hay rangeOfString:tok].location == NSNotFound) {
          matched = NO;
          break;
        }
      }
      if (matched) [shown addObject:st];
    }
  } else {
    for (NSDictionary *f in folders) {
      if ([f[@"id"] isEqual:selected]) {
        NSArray *ids = [f[@"station_ids"] isKindOfClass:[NSArray class]] ? f[@"station_ids"] : @[];
        for (NSString *sid in ids) {
          for (NSDictionary *st in saved) {
            if ([st[@"id"] isEqual:sid]) {
              [shown addObject:st];
              break;
            }
          }
        }
        break;
      }
    }
  }
  BOOL stationsChanged = (self.displayStations.count != shown.count) ||
                         self.emptyLabel.hidden != (shown.count > 0 || (q.length == 0 && recent.count > 0));
  if (!stationsChanged) {
    for (NSUInteger i = 0; i < shown.count; i++) {
      if (![shown[i][@"id"] isEqual:self.displayStations[i][@"id"]] ||
          ![shown[i][@"name"] isEqual:self.displayStations[i][@"name"]]) {
        stationsChanged = YES;
        break;
      }
    }
  }
  BOOL highlightChanged = ![prevStationId isEqualToString:curStationId] ||
                          ![prevState isEqualToString:curState];
  self.displayStations = shown;
  self.emptyLabel.text = q.length > 0 ? @"No saved stations match your filter."
                                      : @"No stations in this folder yet.";
  self.emptyLabel.hidden = (shown.count > 0 || (q.length == 0 && recent.count > 0));
  if (stationsChanged || recentChanged || highlightChanged) {
    [self.tableView reloadData];
  }

  if (foldersChanged) {
    [self rebuildFolderChips];
  }
}

- (BOOL)lastFoldersSnapshotEqual:(NSArray *)folders {
  for (NSUInteger i = 0; i < folders.count; i++) {
    NSDictionary *a = folders[i];
    NSDictionary *b = self.folders[i];
    if (![a[@"id"] isEqual:b[@"id"]] || ![a[@"name"] isEqual:b[@"name"]]) {
      return NO;
    }
  }
  return YES;
}

- (void)rebuildFolderChips {
  for (UIView *v in [self.foldersStack.arrangedSubviews copy]) {
    [self.foldersStack removeArrangedSubview:v];
    [v removeFromSuperview];
  }
  NSInteger idx = 0;
  for (NSDictionary *f in self.folders) {
    NSString *fid = f[@"id"] ?: @"";
    NSString *fname = f[@"name"] ?: fid;
    NSNumber *count = [f[@"station_count"] isKindOfClass:[NSNumber class]] ? f[@"station_count"] : @0;
    BOOL selected = [fid isEqualToString:self.selectedFolderId];
    BOOL activeSw = [fid isEqualToString:self.activeSwitchFolderId];
    NSString *label = [NSString stringWithFormat:@"%@ (%@)%@", fname, count, activeSw ? @" ★" : @""];
    UIButton *chip = PRMakePillButton(label,
                                      selected ? PRAccentColor() : PRCardBackgroundColor(),
                                      selected ? [UIColor whiteColor] : [UIColor labelColor]);
    chip.tag = idx;
    [chip addTarget:self action:@selector(onFolderChipTapped:) forControlEvents:UIControlEventTouchUpInside];
    [self.foldersStack addArrangedSubview:chip];
    idx++;
  }
}

- (void)onFolderChipTapped:(UIButton *)sender {
  if (sender.tag >= 0 && (NSUInteger)sender.tag < self.folders.count) {
    NSString *fid = self.folders[(NSUInteger)sender.tag][@"id"];
    if (fid.length > 0) {
      pradio_ios_select_folder(fid.UTF8String);
    }
  }
}

- (void)onUseSwitchFolderTapped {
  if (self.selectedFolderId.length > 0) {
    pradio_ios_set_active_switch_folder(self.selectedFolderId.UTF8String);
  }
}

- (void)onFolderMenuTapped {
  UIAlertController *sheet =
      [UIAlertController alertControllerWithTitle:@"Folder Actions"
                                          message:nil
                                   preferredStyle:UIAlertControllerStyleActionSheet];
  __weak typeof(self) weakSelf = self;
  [sheet addAction:[UIAlertAction actionWithTitle:@"New Folder"
                                            style:UIAlertActionStyleDefault
                                          handler:^(UIAlertAction *action) {
                                            (void)action;
                                            [weakSelf onNewFolderTapped];
                                          }]];
  [sheet addAction:[UIAlertAction actionWithTitle:@"Rename Current Folder"
                                            style:UIAlertActionStyleDefault
                                          handler:^(UIAlertAction *action) {
                                            (void)action;
                                            [weakSelf onRenameFolderTapped];
                                          }]];
  if (self.folders.count > 1) {
    [sheet addAction:[UIAlertAction actionWithTitle:@"Delete Current Folder"
                                              style:UIAlertActionStyleDestructive
                                            handler:^(UIAlertAction *action) {
                                              (void)action;
                                              if (weakSelf.selectedFolderId.length > 0) {
                                                pradio_ios_delete_folder(weakSelf.selectedFolderId.UTF8String);
                                              }
                                            }]];
  }
  [sheet addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
  if (sheet.popoverPresentationController) {
    sheet.popoverPresentationController.sourceView = self.view;
    sheet.popoverPresentationController.sourceRect =
        CGRectMake(CGRectGetMidX(self.view.bounds), 140.0, 1.0, 1.0);
  }
  [self presentViewController:sheet animated:YES completion:nil];
}

- (void)onRenameFolderTapped {
  NSString *curName = @"";
  for (NSDictionary *f in self.folders) {
    if ([f[@"id"] isEqualToString:self.selectedFolderId]) {
      curName = f[@"name"] ?: @"";
      break;
    }
  }
  UIAlertController *alert =
      [UIAlertController alertControllerWithTitle:@"Rename Folder"
                                          message:nil
                                   preferredStyle:UIAlertControllerStyleAlert];
  [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
    tf.text = curName;
    tf.placeholder = @"Folder name";
  }];
  [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
  __weak typeof(self) weakSelf = self;
  [alert addAction:[UIAlertAction actionWithTitle:@"Save"
                                            style:UIAlertActionStyleDefault
                                          handler:^(UIAlertAction *action) {
                                            (void)action;
                                            NSString *name = alert.textFields.firstObject.text;
                                            if (name.length > 0 && weakSelf.selectedFolderId.length > 0) {
                                              pradio_ios_rename_folder(weakSelf.selectedFolderId.UTF8String,
                                                                       name.UTF8String);
                                            }
                                          }]];
  [self presentViewController:alert animated:YES completion:nil];
}

- (void)onNewFolderTapped {
  UIAlertController *alert =
      [UIAlertController alertControllerWithTitle:@"New Folder"
                                          message:@"Enter a name for the new favorites folder"
                                   preferredStyle:UIAlertControllerStyleAlert];
  [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
    tf.placeholder = @"Folder name";
  }];
  [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
  [alert addAction:[UIAlertAction actionWithTitle:@"Create"
                                            style:UIAlertActionStyleDefault
                                          handler:^(UIAlertAction *action) {
    NSString *name = alert.textFields.firstObject.text;
    if (name.length > 0) {
      pradio_ios_create_folder(name.UTF8String);
    }
  }]];
  [self presentViewController:alert animated:YES completion:nil];
}

- (void)onAddStreamTapped {
  UIAlertController *alert =
      [UIAlertController alertControllerWithTitle:@"Add Stream"
                                          message:@"Add a custom internet radio stream to this folder"
                                   preferredStyle:UIAlertControllerStyleAlert];
  [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
    tf.placeholder = @"Station name";
  }];
  [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
    tf.placeholder = @"Stream URL (https://...)";
    tf.keyboardType = UIKeyboardTypeURL;
    tf.autocapitalizationType = UITextAutocapitalizationTypeNone;
    tf.autocorrectionType = UITextAutocorrectionTypeNo;
  }];
  [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
  [alert addAction:[UIAlertAction actionWithTitle:@"Add"
                                            style:UIAlertActionStyleDefault
                                          handler:^(UIAlertAction *action) {
    NSString *name = alert.textFields[0].text ?: @"";
    NSString *url = alert.textFields[1].text ?: @"";
    if (url.length > 0) {
      pradio_ios_add_custom_station(name.UTF8String, url.UTF8String,
                                    self.selectedFolderId.UTF8String);
    }
  }]];
  [self presentViewController:alert animated:YES completion:nil];
}

#pragma mark UISearchBarDelegate

- (void)searchBar:(UISearchBar *)searchBar textDidChange:(NSString *)searchText {
  (void)searchBar;
  self.filterQuery = searchText ?: @"";
  // Rebuild filtered list immediately from cached state.
  NSMutableArray<NSDictionary *> *shown = [NSMutableArray array];
  NSString *q = [[self.filterQuery stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]
      lowercaseString];
  if (q.length > 0) {
    NSArray<NSString *> *tokens =
        [q componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    for (NSDictionary *st in self.savedStations) {
      NSString *name = [st[@"name"] isKindOfClass:[NSString class]] ? st[@"name"] : @"";
      NSString *country = [st[@"country"] isKindOfClass:[NSString class]] ? st[@"country"] : @"";
      NSString *codec = [st[@"codec"] isKindOfClass:[NSString class]] ? st[@"codec"] : @"";
      NSString *url = [st[@"stream_url"] isKindOfClass:[NSString class]] ? st[@"stream_url"] : @"";
      NSString *hay = [[NSString stringWithFormat:@"%@ %@ %@ %@", name, country, codec, url] lowercaseString];
      BOOL matched = YES;
      for (NSString *tok in tokens) {
        if (tok.length == 0) continue;
        if ([hay rangeOfString:tok].location == NSNotFound) {
          matched = NO;
          break;
        }
      }
      if (matched) [shown addObject:st];
    }
  } else {
    for (NSDictionary *f in self.folders) {
      if ([f[@"id"] isEqual:self.selectedFolderId]) {
        NSArray *ids = [f[@"station_ids"] isKindOfClass:[NSArray class]] ? f[@"station_ids"] : @[];
        for (NSString *sid in ids) {
          for (NSDictionary *st in self.savedStations) {
            if ([st[@"id"] isEqual:sid]) {
              [shown addObject:st];
              break;
            }
          }
        }
        break;
      }
    }
  }
  self.displayStations = shown;
  self.emptyLabel.text = q.length > 0 ? @"No saved stations match your filter."
                                      : @"No stations in this folder yet.";
  self.emptyLabel.hidden = (shown.count > 0 || (q.length == 0 && self.recentStations.count > 0));
  [self.tableView reloadData];
}

- (void)searchBarSearchButtonClicked:(UISearchBar *)searchBar {
  [searchBar resignFirstResponder];
}

- (BOOL)hasRecentSection {
  NSString *q = [self.filterQuery ?: @"" stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
  return q.length == 0 && self.recentStations.count > 0;
}

#pragma mark UITableViewDataSource / Delegate

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tableView {
  (void)tableView;
  return [self hasRecentSection] ? 2 : 1;
}

- (NSString *)tableView:(UITableView *)tableView titleForHeaderInSection:(NSInteger)section {
  (void)tableView;
  if ([self hasRecentSection] && section == 0) {
    return @"Recently Played";
  }
  NSString *q = [self.filterQuery ?: @"" stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
  if (q.length > 0) {
    return [NSString stringWithFormat:@"Matching \"%@\"", q];
  }
  return @"Folder Stations";
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section {
  (void)tableView;
  if ([self hasRecentSection] && section == 0) {
    return (NSInteger)self.recentStations.count + 1;
  }
  return (NSInteger)self.displayStations.count;
}

- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath {
  if ([self hasRecentSection] && indexPath.section == 0) {
    if ((NSUInteger)indexPath.row == self.recentStations.count) {
      static NSString *clearId = @"ClearRecentCell";
      UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:clearId];
      if (!cell) {
        cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:clearId];
      }
      cell.textLabel.text = @"Clear Recently Played";
      cell.textLabel.textColor = [UIColor systemRedColor];
      cell.accessoryType = UITableViewCellAccessoryNone;
      return cell;
    }
    static NSString *recId = @"RecentStationCell";
    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:recId];
    if (!cell) {
      cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:recId];
      cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    }
    NSDictionary *st = self.recentStations[(NSUInteger)indexPath.row];
    NSString *sid = st[@"id"] ?: @"";
    BOOL activePlayback = [self.playbackState isEqualToString:@"playing"] ||
                          [self.playbackState isEqualToString:@"connecting"] ||
                          [self.playbackState isEqualToString:@"buffering"];
    BOOL isCurrent = activePlayback && sid.length > 0 && [sid isEqualToString:self.currentStationId];
    cell.textLabel.text = st[@"name"] ?: @"Station";
    cell.textLabel.textColor = isCurrent ? PRAccentColor() : [UIColor labelColor];
    cell.detailTextLabel.text = isCurrent ? @"▶ Playing now" : (st[@"country"] ?: @"Recently played");
    cell.detailTextLabel.textColor = isCurrent ? PRAccentColor() : [UIColor secondaryLabelColor];
    return cell;
  }
  static NSString *cellId = @"FavStationCell";
  UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:cellId];
  if (!cell) {
    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:cellId];
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
  }
  NSDictionary *st = self.displayStations[(NSUInteger)indexPath.row];
  NSString *sid = st[@"id"] ?: @"";
  BOOL activePlayback = [self.playbackState isEqualToString:@"playing"] ||
                        [self.playbackState isEqualToString:@"connecting"] ||
                        [self.playbackState isEqualToString:@"buffering"];
  BOOL isCurrent = activePlayback && sid.length > 0 && [sid isEqualToString:self.currentStationId];

  cell.textLabel.text = st[@"name"] ?: @"Station";
  cell.textLabel.textColor = isCurrent ? PRAccentColor() : [UIColor labelColor];

  NSString *codec = st[@"codec"] ?: @"Stream";
  NSNumber *bitrate = [st[@"bitrate"] isKindOfClass:[NSNumber class]] ? st[@"bitrate"] : @0;
  NSString *country = st[@"country"] ?: @"";
  NSString *meta = [NSString stringWithFormat:@"%@ %@ kbps%@%@",
                                              codec, bitrate,
                                              country.length > 0 ? @" • " : @"",
                                              country];
  cell.detailTextLabel.text = isCurrent ? [NSString stringWithFormat:@"▶ Playing • %@", meta] : meta;
  cell.detailTextLabel.textColor = isCurrent ? PRAccentColor() : [UIColor secondaryLabelColor];
  return cell;
}

- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  if ([self hasRecentSection] && indexPath.section == 0) {
    if ((NSUInteger)indexPath.row == self.recentStations.count) {
      pradio_ios_clear_recent_stations();
      return;
    }
    if ((NSUInteger)indexPath.row < self.recentStations.count) {
      NSString *sid = self.recentStations[(NSUInteger)indexPath.row][@"id"] ?: @"";
      if (sid.length > 0) {
        pradio_ios_play_recent_station(sid.UTF8String);
      }
    }
    return;
  }
  if ((NSUInteger)indexPath.row >= self.displayStations.count) return;
  NSString *sid = self.displayStations[(NSUInteger)indexPath.row][@"id"] ?: @"";
  if ([sid isEqualToString:self.currentStationId] &&
      ([self.playbackState isEqualToString:@"playing"] ||
       [self.playbackState isEqualToString:@"connecting"] ||
       [self.playbackState isEqualToString:@"buffering"])) {
    pradio_ios_toggle_play_stop();
  } else if (sid.length > 0) {
    pradio_ios_play_station_id(sid.UTF8String);
  }
}

- (UISwipeActionsConfiguration *)tableView:(UITableView *)tableView
    leadingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath *)indexPath {
  (void)tableView;
  if ([self hasRecentSection] && indexPath.section == 0) return nil;
  if ((NSUInteger)indexPath.row >= self.displayStations.count) return nil;
  NSString *sid = self.displayStations[(NSUInteger)indexPath.row][@"id"] ?: @"";
  __weak typeof(self) weakSelf = self;
  UIContextualAction *up = [UIContextualAction
      contextualActionWithStyle:UIContextualActionStyleNormal
                          title:@"Up"
                        handler:^(UIContextualAction *action, UIView *sourceView, void (^completion)(BOOL)) {
                          (void)action;
                          (void)sourceView;
                          pradio_ios_move_station_in_folder(weakSelf.selectedFolderId.UTF8String,
                                                            sid.UTF8String, -1);
                          completion(YES);
                        }];
  up.backgroundColor = PRAccentColor();
  UIContextualAction *down = [UIContextualAction
      contextualActionWithStyle:UIContextualActionStyleNormal
                          title:@"Down"
                        handler:^(UIContextualAction *action, UIView *sourceView, void (^completion)(BOOL)) {
                          (void)action;
                          (void)sourceView;
                          pradio_ios_move_station_in_folder(weakSelf.selectedFolderId.UTF8String,
                                                            sid.UTF8String, 1);
                          completion(YES);
                        }];
  down.backgroundColor = [UIColor systemIndigoColor];
  return [UISwipeActionsConfiguration configurationWithActions:@[ up, down ]];
}

- (UISwipeActionsConfiguration *)tableView:(UITableView *)tableView
    trailingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath *)indexPath {
  (void)tableView;
  if ([self hasRecentSection] && indexPath.section == 0) return nil;
  if ((NSUInteger)indexPath.row >= self.displayStations.count) return nil;
  NSDictionary *st = self.displayStations[(NSUInteger)indexPath.row];
  NSString *sid = st[@"id"] ?: @"";
  NSString *curName = st[@"name"] ?: @"";
  NSString *curUrl = st[@"stream_url"] ?: @"";
  __weak typeof(self) weakSelf = self;
  UIContextualAction *remove = [UIContextualAction
      contextualActionWithStyle:UIContextualActionStyleDestructive
                          title:@"Remove"
                        handler:^(UIContextualAction *action, UIView *sourceView, void (^completion)(BOOL)) {
                          (void)action;
                          (void)sourceView;
                          pradio_ios_remove_station_from_folder(sid.UTF8String,
                                                                weakSelf.selectedFolderId.UTF8String);
                          completion(YES);
                        }];
  UIContextualAction *edit = [UIContextualAction
      contextualActionWithStyle:UIContextualActionStyleNormal
                          title:@"Edit"
                        handler:^(UIContextualAction *action, UIView *sourceView, void (^completion)(BOOL)) {
                          (void)action;
                          (void)sourceView;
                          UIAlertController *alert =
                              [UIAlertController alertControllerWithTitle:@"Edit Station"
                                                                  message:nil
                                                           preferredStyle:UIAlertControllerStyleAlert];
                          [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
                            tf.text = curName;
                            tf.placeholder = @"Station name";
                          }];
                          [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
                            tf.text = curUrl;
                            tf.placeholder = @"Stream URL";
                            tf.keyboardType = UIKeyboardTypeURL;
                            tf.autocapitalizationType = UITextAutocapitalizationTypeNone;
                            tf.autocorrectionType = UITextAutocorrectionTypeNo;
                          }];
                          [alert addAction:[UIAlertAction actionWithTitle:@"Cancel"
                                                                    style:UIAlertActionStyleCancel
                                                                  handler:nil]];
                          [alert addAction:[UIAlertAction actionWithTitle:@"Save"
                                                                    style:UIAlertActionStyleDefault
                                                                  handler:^(UIAlertAction *a) {
                                                                    (void)a;
                                                                    NSString *n = alert.textFields[0].text ?: @"";
                                                                    NSString *u = alert.textFields[1].text ?: @"";
                                                                    if (u.length > 0) {
                                                                      pradio_ios_edit_station(sid.UTF8String,
                                                                                              n.UTF8String,
                                                                                              u.UTF8String);
                                                                    }
                                                                  }]];
                          [weakSelf presentViewController:alert animated:YES completion:nil];
                          completion(YES);
                        }];
  edit.backgroundColor = [UIColor systemBlueColor];
  return [UISwipeActionsConfiguration configurationWithActions:@[ remove, edit ]];
}

@end

#pragma mark - Explore View Controller

static UIButton *PRMakeExploreChip(NSString *title, BOOL selected) {
  UIColor *bg = selected ? PRAccentColor() : PRCardBackgroundColor();
  UIColor *fg = selected ? [UIColor whiteColor] : [UIColor labelColor];
  UIButton *btn = PRMakePillButton(title, bg, fg);
  btn.titleLabel.font = [UIFont systemFontOfSize:13.0 weight:UIFontWeightSemibold];
  btn.layer.cornerRadius = 11.0;
  btn.contentEdgeInsets = UIEdgeInsetsMake(7.0, 11.0, 7.0, 11.0);
  return btn;
}

@interface PRFilterPickerItem : NSObject
@property(nonatomic, copy) NSString *title;
@property(nonatomic, copy) NSString *value;
@property(nonatomic, copy) NSString *code;
@property(nonatomic, copy) NSString *searchText;
@property(nonatomic, assign) BOOL selected;
@property(nonatomic, assign) BOOL pinned;
@end

@implementation PRFilterPickerItem
@end

@interface PRSearchPickerViewController
    : UIViewController <UITableViewDataSource, UITableViewDelegate, UISearchBarDelegate>
@property(nonatomic, copy) NSString *pickerTitle;
@property(nonatomic, copy) NSString *headerNote;
@property(nonatomic, copy) NSArray<PRFilterPickerItem *> *allItems;
@property(nonatomic, copy) NSArray<PRFilterPickerItem *> *filteredItems;
@property(nonatomic, assign) BOOL showSearchBar;
@property(nonatomic, copy) void (^onSelect)(PRFilterPickerItem *item);
@property(nonatomic, strong) UISearchBar *searchBar;
@property(nonatomic, strong) UITableView *tableView;
@property(nonatomic, copy) NSString *searchQuery;
@end

@implementation PRSearchPickerViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = self.pickerTitle ?: @"Select Filter";
  self.view.backgroundColor = PRGroupedBackgroundColor();
  self.searchQuery = @"";
  self.navigationItem.leftBarButtonItem =
      [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemCancel
                                                    target:self
                                                    action:@selector(onCancelTapped)];

  self.searchBar = [[UISearchBar alloc] init];
  self.searchBar.translatesAutoresizingMaskIntoConstraints = NO;
  self.searchBar.delegate = self;
  self.searchBar.placeholder =
      [NSString stringWithFormat:@"Search %@", self.pickerTitle ?: @"filters"];
  self.searchBar.searchBarStyle = UISearchBarStyleMinimal;
  self.searchBar.autocapitalizationType = UITextAutocapitalizationTypeNone;
  self.searchBar.autocorrectionType = UITextAutocorrectionTypeNo;
  self.searchBar.hidden = !self.showSearchBar;
  [self.view addSubview:self.searchBar];

  self.tableView = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStylePlain];
  self.tableView.translatesAutoresizingMaskIntoConstraints = NO;
  self.tableView.dataSource = self;
  self.tableView.delegate = self;
  self.tableView.rowHeight = UITableViewAutomaticDimension;
  self.tableView.estimatedRowHeight = 46.0;
  self.tableView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
  [self.view addSubview:self.tableView];

  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  CGFloat searchHeight = self.showSearchBar ? 48.0 : 0.0;
  [NSLayoutConstraint activateConstraints:@[
    [self.searchBar.topAnchor constraintEqualToAnchor:safe.topAnchor],
    [self.searchBar.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:8.0],
    [self.searchBar.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-8.0],
    [self.searchBar.heightAnchor constraintEqualToConstant:searchHeight],
    [self.tableView.topAnchor constraintEqualToAnchor:self.searchBar.bottomAnchor],
    [self.tableView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.tableView.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
    [self.tableView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
  ]];

  if (self.headerNote.length > 0) {
    UIView *footer = [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, 1.0, 44.0)];
    UILabel *noteLabel = PRMakeLabel([UIFont systemFontOfSize:12.0 weight:UIFontWeightRegular],
                                     [UIColor secondaryLabelColor]);
    noteLabel.text = self.headerNote;
    noteLabel.textAlignment = NSTextAlignmentCenter;
    [footer addSubview:noteLabel];
    [NSLayoutConstraint activateConstraints:@[
      [noteLabel.centerXAnchor constraintEqualToAnchor:footer.centerXAnchor],
      [noteLabel.centerYAnchor constraintEqualToAnchor:footer.centerYAnchor],
      [noteLabel.leadingAnchor constraintGreaterThanOrEqualToAnchor:footer.leadingAnchor constant:12.0],
      [noteLabel.trailingAnchor constraintLessThanOrEqualToAnchor:footer.trailingAnchor constant:-12.0],
    ]];
    self.tableView.tableFooterView = footer;
  }

  [self applyFilter];
}

- (void)onCancelTapped {
  [self dismissViewControllerAnimated:YES completion:nil];
}

- (void)applyFilter {
  NSString *trimmed =
      [self.searchQuery stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
  NSString *query = trimmed ?: @"";
  NSArray<PRFilterPickerItem *> *all = self.allItems ?: @[];
  if (query.length == 0) {
    self.filteredItems = all;
  } else {
    NSMutableArray<PRFilterPickerItem *> *out = [NSMutableArray array];
    for (PRFilterPickerItem *item in all) {
      if (item.pinned) {
        [out addObject:item];
        continue;
      }
      NSString *haystack = item.searchText.length > 0 ? item.searchText : (item.title ?: @"");
      NSRange found = [haystack rangeOfString:query
                                      options:(NSCaseInsensitiveSearch |
                                               NSDiacriticInsensitiveSearch)];
      if (found.location != NSNotFound) {
        [out addObject:item];
      }
    }
    self.filteredItems = [out copy];
  }
  [self.tableView reloadData];
}

#pragma mark UISearchBarDelegate

- (void)searchBar:(UISearchBar *)searchBar textDidChange:(NSString *)searchText {
  (void)searchBar;
  self.searchQuery = searchText ?: @"";
  [self applyFilter];
}

- (void)searchBarSearchButtonClicked:(UISearchBar *)searchBar {
  [searchBar resignFirstResponder];
}

- (void)searchBarCancelButtonClicked:(UISearchBar *)searchBar {
  searchBar.text = @"";
  self.searchQuery = @"";
  [searchBar resignFirstResponder];
  [self applyFilter];
}

#pragma mark UITableViewDataSource / Delegate

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tableView {
  (void)tableView;
  return 1;
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section {
  (void)tableView;
  (void)section;
  return (NSInteger)self.filteredItems.count;
}

- (UITableViewCell *)tableView:(UITableView *)tableView
         cellForRowAtIndexPath:(NSIndexPath *)indexPath {
  static NSString *cellId = @"PRFilterPickerCell";
  UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:cellId];
  if (!cell) {
    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault
                                  reuseIdentifier:cellId];
    cell.textLabel.font = [UIFont systemFontOfSize:15.0 weight:UIFontWeightRegular];
    cell.textLabel.adjustsFontSizeToFitWidth = YES;
    cell.textLabel.minimumScaleFactor = 0.8;
  }
  PRFilterPickerItem *item = self.filteredItems[(NSUInteger)indexPath.row];
  cell.textLabel.text = item.title;
  cell.textLabel.textColor = item.selected ? PRAccentColor() : [UIColor labelColor];
  cell.accessoryType =
      item.selected ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone;
  return cell;
}

- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  if (indexPath.row < 0 || (NSUInteger)indexPath.row >= self.filteredItems.count) {
    return;
  }
  PRFilterPickerItem *item = self.filteredItems[(NSUInteger)indexPath.row];
  void (^callback)(PRFilterPickerItem *) = self.onSelect;
  [self dismissViewControllerAnimated:YES
                           completion:^{
                             if (callback) {
                               callback(item);
                             }
                           }];
}

@end

@interface PRExploreViewController
    : PRStateViewController <UISearchBarDelegate, UITableViewDataSource, UITableViewDelegate>
@property(nonatomic, strong) UISearchBar *searchBar;
@property(nonatomic, strong) UIScrollView *filterScroll;
@property(nonatomic, strong) UIStackView *filterStack;
@property(nonatomic, strong) UILabel *activeFiltersLabel;
@property(nonatomic, strong) UILabel *statusLabel;
@property(nonatomic, strong) UITableView *tableView;
@property(nonatomic, strong) NSArray<NSDictionary *> *results;
@property(nonatomic, copy) NSString *activeTag;
@property(nonatomic, copy) NSString *activeCountry;
@property(nonatomic, copy) NSString *activeCountryCode;
@property(nonatomic, copy) NSString *activeLanguage;
@property(nonatomic, copy) NSString *activeCodec;
@property(nonatomic, copy) NSString *activeOrder;
@property(nonatomic, assign) NSInteger bitrateMin;
@property(nonatomic, assign) NSInteger votesMin;
@property(nonatomic, assign) BOOL httpsOnly;
@property(nonatomic, copy) NSString *currentQuery;
@property(nonatomic, strong) NSArray<NSDictionary *> *countries;
@property(nonatomic, strong) NSArray<NSDictionary *> *languages;
@property(nonatomic, strong) NSArray<NSDictionary *> *tags;
@property(nonatomic, copy) NSString *lastFilterBarKey;
@property(nonatomic, copy) NSString *lastStatusText;
@property(nonatomic, assign) BOOL catalogSyncing;
@property(nonatomic, assign) NSInteger catalogCount;
@property(nonatomic, assign) NSInteger catalogProgress;
@property(nonatomic, assign) BOOL directoryHasMore;
@property(nonatomic, assign) BOOL directoryLoading;
@property(nonatomic, assign) BOOL didInitialSearch;
@end

@interface PRExploreViewController ()
- (void)performCurrentFilterSearch;
@end

@implementation PRExploreViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = @"Explore";
  self.view.backgroundColor = PRGroupedBackgroundColor();
  self.results = @[];
  self.countries = @[];
  self.languages = @[];
  self.tags = @[];
  self.activeTag = @"";
  self.activeCountry = @"";
  self.activeCountryCode = @"";
  self.activeLanguage = @"";
  self.activeCodec = @"";
  self.activeOrder = @"votes";
  self.bitrateMin = 0;
  self.votesMin = 0;
  self.httpsOnly = NO;
  self.currentQuery = @"";
  self.catalogSyncing = NO;
  self.catalogCount = 0;
  self.catalogProgress = 0;
  self.directoryHasMore = NO;
  self.directoryLoading = NO;
  self.didInitialSearch = NO;

  self.searchBar = [[UISearchBar alloc] init];
  self.searchBar.translatesAutoresizingMaskIntoConstraints = NO;
  self.searchBar.placeholder = @"Search radio-browser.info stations";
  self.searchBar.delegate = self;
  self.searchBar.searchBarStyle = UISearchBarStyleMinimal;
  self.searchBar.autocapitalizationType = UITextAutocapitalizationTypeNone;
  self.searchBar.autocorrectionType = UITextAutocorrectionTypeNo;
  [self.view addSubview:self.searchBar];

  self.filterScroll = [[UIScrollView alloc] init];
  self.filterScroll.translatesAutoresizingMaskIntoConstraints = NO;
  self.filterScroll.showsHorizontalScrollIndicator = NO;
  self.filterScroll.alwaysBounceHorizontal = YES;
  [self.view addSubview:self.filterScroll];

  self.filterStack = [[UIStackView alloc] init];
  self.filterStack.translatesAutoresizingMaskIntoConstraints = NO;
  self.filterStack.axis = UILayoutConstraintAxisHorizontal;
  self.filterStack.spacing = 8.0;
  self.filterStack.alignment = UIStackViewAlignmentCenter;
  [self.filterScroll addSubview:self.filterStack];
  [NSLayoutConstraint activateConstraints:@[
    [self.filterStack.topAnchor constraintEqualToAnchor:self.filterScroll.contentLayoutGuide.topAnchor],
    [self.filterStack.bottomAnchor constraintEqualToAnchor:self.filterScroll.contentLayoutGuide.bottomAnchor],
    [self.filterStack.leadingAnchor constraintEqualToAnchor:self.filterScroll.contentLayoutGuide.leadingAnchor constant:12.0],
    [self.filterStack.trailingAnchor constraintEqualToAnchor:self.filterScroll.contentLayoutGuide.trailingAnchor constant:-12.0],
    [self.filterStack.heightAnchor constraintEqualToAnchor:self.filterScroll.frameLayoutGuide.heightAnchor],
  ]];

  self.activeFiltersLabel = PRMakeLabel([UIFont systemFontOfSize:12.0 weight:UIFontWeightSemibold],
                                        [UIColor secondaryLabelColor]);
  self.activeFiltersLabel.hidden = YES;

  self.statusLabel = PRMakeLabel([UIFont systemFontOfSize:13.0 weight:UIFontWeightRegular],
                                 [UIColor secondaryLabelColor]);
  self.statusLabel.text = @"Select a filter or search stations";

  UIStackView *labelsStack = [[UIStackView alloc] init];
  labelsStack.translatesAutoresizingMaskIntoConstraints = NO;
  labelsStack.axis = UILayoutConstraintAxisVertical;
  labelsStack.spacing = 4.0;
  labelsStack.alignment = UIStackViewAlignmentFill;
  [labelsStack addArrangedSubview:self.activeFiltersLabel];
  [labelsStack addArrangedSubview:self.statusLabel];
  [self.view addSubview:labelsStack];

  self.tableView = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStyleInsetGrouped];
  self.tableView.translatesAutoresizingMaskIntoConstraints = NO;
  self.tableView.dataSource = self;
  self.tableView.delegate = self;
  self.tableView.rowHeight = UITableViewAutomaticDimension;
  self.tableView.estimatedRowHeight = 68.0;
  [self.view addSubview:self.tableView];

  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [self.searchBar.topAnchor constraintEqualToAnchor:safe.topAnchor constant:4.0],
    [self.searchBar.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:8.0],
    [self.searchBar.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-8.0],

    [self.filterScroll.topAnchor constraintEqualToAnchor:self.searchBar.bottomAnchor constant:2.0],
    [self.filterScroll.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.filterScroll.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
    [self.filterScroll.heightAnchor constraintEqualToConstant:44.0],

    [labelsStack.topAnchor constraintEqualToAnchor:self.filterScroll.bottomAnchor constant:4.0],
    [labelsStack.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:20.0],
    [labelsStack.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-20.0],

    [self.tableView.topAnchor constraintEqualToAnchor:labelsStack.bottomAnchor constant:4.0],
    [self.tableView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.tableView.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
    [self.tableView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
  ]];

  [self rebuildFilterBarIfNeeded];
}

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  pradio_ios_load_directory_facets();
  if (!self.didInitialSearch) {
    self.didInitialSearch = YES;
    [self triggerSearchWithOffset:0 append:0];
  }
}

- (void)clearArrangedSubviews:(UIStackView *)stack {
  for (UIView *v in [stack.arrangedSubviews copy]) {
    [stack removeArrangedSubview:v];
    [v removeFromSuperview];
  }
}

- (BOOL)hasActiveFilters {
  NSString *query = self.currentQuery ?: @"";
  BOOL nonDefaultSort =
      self.activeOrder.length > 0 && ![self.activeOrder isEqualToString:@"votes"];
  return query.length > 0 || self.activeTag.length > 0 || self.activeCountry.length > 0 ||
         self.activeCountryCode.length > 0 || self.activeLanguage.length > 0 ||
         self.activeCodec.length > 0 || self.bitrateMin > 0 || self.votesMin > 0 || self.httpsOnly ||
         nonDefaultSort;
}

- (void)resetFilters {
  self.activeTag = @"";
  self.activeCountry = @"";
  self.activeCountryCode = @"";
  self.activeLanguage = @"";
  self.activeCodec = @"";
  self.activeOrder = @"votes";
  self.bitrateMin = 0;
  self.votesMin = 0;
  self.httpsOnly = NO;
  self.currentQuery = @"";
  self.searchBar.text = @"";
}

- (NSString *)sortButtonTitleForOrder:(NSString *)order {
  if ([order isEqualToString:@"clickcount"]) return @"Most Clicked";
  if ([order isEqualToString:@"name"]) return @"Name A-Z";
  if ([order isEqualToString:@"bitrate"]) return @"Bitrate High";
  if ([order isEqualToString:@"country"]) return @"Country A-Z";
  if ([order isEqualToString:@"language"]) return @"Language A-Z";
  if ([order isEqualToString:@"codec"]) return @"Codec A-Z";
  if ([order isEqualToString:@"random"]) return @"Surprise";
  return @"Most Voted";
}

- (NSString *)sortSummaryNameForOrder:(NSString *)order {
  if ([order isEqualToString:@"clickcount"]) return @"Most Clicked";
  if ([order isEqualToString:@"name"]) return @"Name";
  if ([order isEqualToString:@"bitrate"]) return @"Bitrate";
  if ([order isEqualToString:@"country"]) return @"Country A-Z";
  if ([order isEqualToString:@"language"]) return @"Language A-Z";
  if ([order isEqualToString:@"codec"]) return @"Codec A-Z";
  if ([order isEqualToString:@"random"]) return @"Surprise";
  return @"Votes";
}

- (NSString *)activeFiltersSummary {
  NSMutableArray<NSString *> *parts = [NSMutableArray array];
  NSString *trimmed =
      [(self.currentQuery ?: @"") stringByTrimmingCharactersInSet:
                                         [NSCharacterSet whitespaceAndNewlineCharacterSet]];
  if (trimmed.length > 0) {
    [parts addObject:[NSString stringWithFormat:@"Query=\"%@\"", trimmed]];
  }
  if (self.activeTag.length > 0) {
    [parts addObject:[NSString stringWithFormat:@"Tag=%@", self.activeTag]];
  }
  if (self.activeCountry.length > 0) {
    [parts addObject:[NSString stringWithFormat:@"Country=%@", self.activeCountry]];
  }
  if (self.activeLanguage.length > 0) {
    [parts addObject:[NSString stringWithFormat:@"Language=%@", self.activeLanguage]];
  }
  if (self.activeCodec.length > 0) {
    [parts addObject:[NSString stringWithFormat:@"Codec=%@", self.activeCodec]];
  }
  if (self.bitrateMin > 0) {
    [parts addObject:[NSString stringWithFormat:@"Bitrate≥%ld", (long)self.bitrateMin]];
  }
  if (self.votesMin > 0) {
    [parts addObject:[NSString stringWithFormat:@"Votes≥%ld", (long)self.votesMin]];
  }
  if (self.httpsOnly) {
    [parts addObject:@"HTTPS"];
  }
  if (self.activeOrder.length > 0 && ![self.activeOrder isEqualToString:@"votes"]) {
    [parts addObject:[NSString stringWithFormat:@"Sort=%@",
                                               [self sortSummaryNameForOrder:self.activeOrder]]];
  }
  if (parts.count == 0) {
    return @"";
  }
  return [NSString stringWithFormat:@"Filters: %@", [parts componentsJoinedByString:@" • "]];
}

- (void)rebuildFilterBarIfNeeded {
  BOOL hasFilters = [self hasActiveFilters];
  NSMutableString *key = [NSMutableString string];
  [key appendFormat:@"%@|%@|%@|%@|%@|%@|%ld|%d|%ld|%d|%ld|%ld|%ld|%d|%d",
                     self.activeCountry ?: @"", self.activeCountryCode ?: @"",
                     self.activeLanguage ?: @"", self.activeTag ?: @"",
                     self.activeCodec ?: @"", self.activeOrder ?: @"",
                     (long)self.bitrateMin, (long)self.votesMin, self.httpsOnly ? 1 : 0,
                     (long)self.catalogProgress, self.catalogSyncing ? 1 : 0,
                     (long)self.countries.count, (long)self.languages.count,
                     (long)self.tags.count, hasFilters ? 1 : 0,
                     self.directoryLoading ? 1 : 0];
  if ([key isEqualToString:(self.lastFilterBarKey ?: @"")]) {
    return;
  }
  self.lastFilterBarKey = [key copy];
  [self clearArrangedSubviews:self.filterStack];

  NSString *countryTitle = self.activeCountry.length > 0
                               ? [NSString stringWithFormat:@"Country: %@", self.activeCountry]
                               : @"Country: All";
  UIButton *countryBtn = PRMakeExploreChip(countryTitle, self.activeCountry.length > 0);
  [countryBtn addTarget:self
                 action:@selector(onCountryFilterTapped)
       forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:countryBtn];

  NSString *languageTitle = self.activeLanguage.length > 0
                                ? [NSString stringWithFormat:@"Language: %@", self.activeLanguage]
                                : @"Language: All";
  UIButton *languageBtn = PRMakeExploreChip(languageTitle, self.activeLanguage.length > 0);
  [languageBtn addTarget:self
                  action:@selector(onLanguageFilterTapped)
        forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:languageBtn];

  NSString *tagTitle = self.activeTag.length > 0
                           ? [NSString stringWithFormat:@"Genre/Tag: %@", self.activeTag]
                           : @"Genre/Tag: All";
  UIButton *tagBtn = PRMakeExploreChip(tagTitle, self.activeTag.length > 0);
  [tagBtn addTarget:self
              action:@selector(onTagFilterTapped)
    forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:tagBtn];

  NSString *codecTitle = self.activeCodec.length > 0
                             ? [NSString stringWithFormat:@"Codec: %@", self.activeCodec]
                             : @"Codec: All";
  UIButton *codecBtn = PRMakeExploreChip(codecTitle, self.activeCodec.length > 0);
  [codecBtn addTarget:self
                action:@selector(onCodecFilterTapped)
      forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:codecBtn];

  NSString *bitrateTitle = self.bitrateMin > 0
                               ? [NSString stringWithFormat:@"Bitrate: %ld+ kbps",
                                                            (long)self.bitrateMin]
                               : @"Bitrate: Any";
  UIButton *bitrateBtn = PRMakeExploreChip(bitrateTitle, self.bitrateMin > 0);
  [bitrateBtn addTarget:self
                  action:@selector(onBitrateFilterTapped)
        forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:bitrateBtn];

  NSString *votesTitle = self.votesMin > 0
                             ? [NSString stringWithFormat:@"Votes: %ld+", (long)self.votesMin]
                             : @"Votes: Any";
  UIButton *votesBtn = PRMakeExploreChip(votesTitle, self.votesMin > 0);
  [votesBtn addTarget:self
                action:@selector(onVotesFilterTapped)
      forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:votesBtn];

  BOOL nonDefaultSort =
      self.activeOrder.length > 0 && ![self.activeOrder isEqualToString:@"votes"];
  NSString *sortTitle = [NSString stringWithFormat:@"Sort: %@",
                                                   [self sortButtonTitleForOrder:self.activeOrder]];
  UIButton *sortBtn = PRMakeExploreChip(sortTitle, nonDefaultSort);
  [sortBtn addTarget:self
               action:@selector(onSortFilterTapped)
     forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:sortBtn];

  NSString *httpsTitle = self.httpsOnly ? @"HTTPS: On" : @"HTTPS: Off";
  UIButton *httpsBtn = PRMakeExploreChip(httpsTitle, self.httpsOnly);
  [httpsBtn addTarget:self
                action:@selector(onHttpsToggleTapped)
      forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:httpsBtn];

  NSString *syncTitle = self.catalogSyncing
                            ? [NSString stringWithFormat:@"Syncing %ld...",
                                                         (long)self.catalogProgress]
                            : @"Sync Catalog";
  UIButton *sync = PRMakeExploreChip(syncTitle, NO);
  sync.enabled = !self.catalogSyncing;
  sync.alpha = self.catalogSyncing ? 0.65 : 1.0;
  [sync addTarget:self
            action:@selector(onSyncCatalogTapped)
  forControlEvents:UIControlEventTouchUpInside];
  [self.filterStack addArrangedSubview:sync];

  if (hasFilters) {
    UIButton *clear = PRMakeExploreChip(@"Clear", NO);
    [clear addTarget:self
              action:@selector(onClearFiltersTapped)
    forControlEvents:UIControlEventTouchUpInside];
    [self.filterStack addArrangedSubview:clear];
  }

  NSString *summary = [self activeFiltersSummary];
  self.activeFiltersLabel.text = summary;
  self.activeFiltersLabel.hidden = (summary.length == 0);
}

#pragma mark Filter Pickers

- (NSArray<PRFilterPickerItem *> *)countryPickerItems {
  PRFilterPickerItem *all = [[PRFilterPickerItem alloc] init];
  all.title = @"All Countries";
  all.value = @"";
  all.code = @"";
  all.searchText = @"all countries";
  all.selected = (self.activeCountry.length == 0 && self.activeCountryCode.length == 0);
  all.pinned = YES;
  NSMutableArray<PRFilterPickerItem *> *out = [NSMutableArray arrayWithObject:all];

  NSArray<NSDictionary *> *sorted =
      [self.countries sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a,
                                                                     NSDictionary *b) {
        NSInteger ca = [a[@"station_count"] isKindOfClass:[NSNumber class]]
                           ? [a[@"station_count"] integerValue]
                           : 0;
        NSInteger cb = [b[@"station_count"] isKindOfClass:[NSNumber class]]
                           ? [b[@"station_count"] integerValue]
                           : 0;
        if (ca != cb) {
          return ca > cb ? NSOrderedAscending : NSOrderedDescending;
        }
        NSString *na = [a[@"name"] isKindOfClass:[NSString class]] ? a[@"name"] : @"";
        NSString *nb = [b[@"name"] isKindOfClass:[NSString class]] ? b[@"name"] : @"";
        return [na localizedCaseInsensitiveCompare:nb];
      }];
  for (NSDictionary *d in sorted) {
    if (![d isKindOfClass:[NSDictionary class]]) continue;
    NSString *name = [d[@"name"] isKindOfClass:[NSString class]] ? d[@"name"] : @"";
    NSString *iso = [d[@"iso_code"] isKindOfClass:[NSString class]] ? d[@"iso_code"] : @"";
    NSInteger count = [d[@"station_count"] isKindOfClass:[NSNumber class]]
                          ? [d[@"station_count"] integerValue]
                          : 0;
    if (name.length == 0) continue;
    PRFilterPickerItem *item = [[PRFilterPickerItem alloc] init];
    item.title = count > 0 ? [NSString stringWithFormat:@"%@ (%ld)", name, (long)count] : name;
    item.value = name;
    item.code = iso;
    item.searchText = iso.length > 0 ? [NSString stringWithFormat:@"%@ %@", name, iso] : name;
    item.selected =
        (self.activeCountry.length > 0 &&
         [self.activeCountry caseInsensitiveCompare:name] == NSOrderedSame) ||
        (self.activeCountryCode.length > 0 && iso.length > 0 &&
         [self.activeCountryCode caseInsensitiveCompare:iso] == NSOrderedSame);
    [out addObject:item];
  }
  return out;
}

- (NSArray<PRFilterPickerItem *> *)languagePickerItems {
  PRFilterPickerItem *all = [[PRFilterPickerItem alloc] init];
  all.title = @"All Languages";
  all.value = @"";
  all.searchText = @"all languages";
  all.selected = (self.activeLanguage.length == 0);
  all.pinned = YES;
  NSMutableArray<PRFilterPickerItem *> *out = [NSMutableArray arrayWithObject:all];

  NSArray<NSDictionary *> *sorted =
      [self.languages sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a,
                                                                     NSDictionary *b) {
        NSInteger ca = [a[@"station_count"] isKindOfClass:[NSNumber class]]
                           ? [a[@"station_count"] integerValue]
                           : 0;
        NSInteger cb = [b[@"station_count"] isKindOfClass:[NSNumber class]]
                           ? [b[@"station_count"] integerValue]
                           : 0;
        if (ca != cb) {
          return ca > cb ? NSOrderedAscending : NSOrderedDescending;
        }
        NSString *na = [a[@"name"] isKindOfClass:[NSString class]] ? a[@"name"] : @"";
        NSString *nb = [b[@"name"] isKindOfClass:[NSString class]] ? b[@"name"] : @"";
        return [na localizedCaseInsensitiveCompare:nb];
      }];
  for (NSDictionary *d in sorted) {
    if (![d isKindOfClass:[NSDictionary class]]) continue;
    NSString *name = [d[@"name"] isKindOfClass:[NSString class]] ? d[@"name"] : @"";
    NSInteger count = [d[@"station_count"] isKindOfClass:[NSNumber class]]
                          ? [d[@"station_count"] integerValue]
                          : 0;
    if (name.length == 0) continue;
    PRFilterPickerItem *item = [[PRFilterPickerItem alloc] init];
    item.title = count > 0 ? [NSString stringWithFormat:@"%@ (%ld)", name, (long)count] : name;
    item.value = name;
    item.searchText = name;
    item.selected = (self.activeLanguage.length > 0 &&
                     [self.activeLanguage caseInsensitiveCompare:name] == NSOrderedSame);
    [out addObject:item];
  }
  return out;
}

- (NSArray<PRFilterPickerItem *> *)tagPickerItems {
  PRFilterPickerItem *all = [[PRFilterPickerItem alloc] init];
  all.title = @"All Tags";
  all.value = @"";
  all.searchText = @"all tags";
  all.selected = (self.activeTag.length == 0);
  all.pinned = YES;
  NSMutableArray<PRFilterPickerItem *> *out = [NSMutableArray arrayWithObject:all];

  NSArray<NSDictionary *> *sorted =
      [self.tags sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a,
                                                                NSDictionary *b) {
        NSInteger ca = [a[@"station_count"] isKindOfClass:[NSNumber class]]
                           ? [a[@"station_count"] integerValue]
                           : 0;
        NSInteger cb = [b[@"station_count"] isKindOfClass:[NSNumber class]]
                           ? [b[@"station_count"] integerValue]
                           : 0;
        if (ca != cb) {
          return ca > cb ? NSOrderedAscending : NSOrderedDescending;
        }
        NSString *na = [a[@"name"] isKindOfClass:[NSString class]] ? a[@"name"] : @"";
        NSString *nb = [b[@"name"] isKindOfClass:[NSString class]] ? b[@"name"] : @"";
        return [na localizedCaseInsensitiveCompare:nb];
      }];
  for (NSDictionary *d in sorted) {
    if (![d isKindOfClass:[NSDictionary class]]) continue;
    NSString *name = [d[@"name"] isKindOfClass:[NSString class]] ? d[@"name"] : @"";
    NSInteger count = [d[@"station_count"] isKindOfClass:[NSNumber class]]
                          ? [d[@"station_count"] integerValue]
                          : 0;
    if (name.length == 0) continue;
    PRFilterPickerItem *item = [[PRFilterPickerItem alloc] init];
    item.title = count > 0 ? [NSString stringWithFormat:@"%@ (%ld)", name, (long)count] : name;
    item.value = name;
    item.searchText = name;
    item.selected = (self.activeTag.length > 0 &&
                     [self.activeTag caseInsensitiveCompare:name] == NSOrderedSame);
    [out addObject:item];
  }
  return out;
}

- (NSArray<PRFilterPickerItem *> *)codecPickerItems {
  NSArray<NSString *> *codecs = @[ @"", @"MP3", @"AAC", @"AAC+", @"OGG", @"FLAC", @"HLS" ];
  NSMutableArray<PRFilterPickerItem *> *out = [NSMutableArray array];
  for (NSString *codec in codecs) {
    PRFilterPickerItem *item = [[PRFilterPickerItem alloc] init];
    item.title = codec.length > 0 ? codec : @"All Codecs";
    item.value = codec;
    item.searchText = item.title;
    item.selected =
        (codec.length == 0 && self.activeCodec.length == 0) ||
        (codec.length > 0 && self.activeCodec.length > 0 &&
         [self.activeCodec caseInsensitiveCompare:codec] == NSOrderedSame);
    [out addObject:item];
  }
  return out;
}

- (NSArray<PRFilterPickerItem *> *)bitratePickerItems {
  NSArray<NSNumber *> *values = @[ @0, @64, @128, @192, @256 ];
  NSMutableArray<PRFilterPickerItem *> *out = [NSMutableArray array];
  for (NSNumber *num in values) {
    NSInteger val = num.integerValue;
    PRFilterPickerItem *item = [[PRFilterPickerItem alloc] init];
    item.title = val > 0 ? [NSString stringWithFormat:@"%ld+ kbps", (long)val] : @"Any";
    item.value = [NSString stringWithFormat:@"%ld", (long)val];
    item.searchText = item.title;
    item.selected = (val == self.bitrateMin);
    [out addObject:item];
  }
  return out;
}

- (NSArray<PRFilterPickerItem *> *)sortPickerItems {
  NSArray<NSString *> *orders = @[ @"votes", @"clickcount", @"name", @"bitrate", @"country", @"language", @"codec", @"random" ];
  NSMutableArray<PRFilterPickerItem *> *out = [NSMutableArray array];
  for (NSString *order in orders) {
    PRFilterPickerItem *item = [[PRFilterPickerItem alloc] init];
    item.title = [self sortButtonTitleForOrder:order];
    item.value = order;
    item.searchText = item.title;
    item.selected = [order isEqualToString:(self.activeOrder ?: @"votes")];
    [out addObject:item];
  }
  return out;
}

- (void)presentPickerWithTitle:(NSString *)title
                         items:(NSArray<PRFilterPickerItem *> *)items
                    showSearch:(BOOL)showSearch
                    headerNote:(NSString *)headerNote
                         block:(void (^)(PRFilterPickerItem *item))block {
  PRSearchPickerViewController *picker = [[PRSearchPickerViewController alloc] init];
  picker.pickerTitle = title;
  picker.allItems = items;
  picker.showSearchBar = showSearch;
  picker.headerNote = headerNote;
  picker.onSelect = block;
  picker.preferredContentSize = CGSizeMake(540.0, 620.0);
  UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:picker];
  nav.modalPresentationStyle = UIModalPresentationFormSheet;
  [self presentViewController:nav animated:YES completion:nil];
}

#pragma mark Filter Actions

- (void)onCountryFilterTapped {
  NSArray<PRFilterPickerItem *> *items = [self countryPickerItems];
  NSString *note = self.countries.count > 0
                       ? [NSString stringWithFormat:@"%lu countries available",
                                                    (unsigned long)(items.count - 1)]
                       : @"Countries not loaded yet";
  __weak typeof(self) weakSelf = self;
  [self presentPickerWithTitle:@"Country"
                         items:items
                    showSearch:YES
                    headerNote:note
                         block:^(PRFilterPickerItem *item) {
                           PRExploreViewController *strongSelf = weakSelf;
                           if (!strongSelf) return;
                           strongSelf.activeCountry = item.value ?: @"";
                           strongSelf.activeCountryCode = item.code ?: @"";
                           [strongSelf triggerSearchWithOffset:0 append:0];
                           [strongSelf rebuildFilterBarIfNeeded];
                         }];
}

- (void)onLanguageFilterTapped {
  NSArray<PRFilterPickerItem *> *items = [self languagePickerItems];
  NSString *note = self.languages.count > 0
                       ? [NSString stringWithFormat:@"%lu languages available",
                                                    (unsigned long)(items.count - 1)]
                       : @"Languages not loaded yet";
  __weak typeof(self) weakSelf = self;
  [self presentPickerWithTitle:@"Language"
                         items:items
                    showSearch:YES
                    headerNote:note
                         block:^(PRFilterPickerItem *item) {
                           PRExploreViewController *strongSelf = weakSelf;
                           if (!strongSelf) return;
                           strongSelf.activeLanguage = item.value ?: @"";
                           [strongSelf triggerSearchWithOffset:0 append:0];
                           [strongSelf rebuildFilterBarIfNeeded];
                         }];
}

- (void)onTagFilterTapped {
  NSArray<PRFilterPickerItem *> *items = [self tagPickerItems];
  NSString *note = self.tags.count > 0
                       ? [NSString stringWithFormat:@"%lu tags available",
                                                    (unsigned long)(items.count - 1)]
                       : @"Tags not loaded yet";
  __weak typeof(self) weakSelf = self;
  [self presentPickerWithTitle:@"Genre / Tag"
                         items:items
                    showSearch:YES
                    headerNote:note
                         block:^(PRFilterPickerItem *item) {
                           PRExploreViewController *strongSelf = weakSelf;
                           if (!strongSelf) return;
                           strongSelf.activeTag = item.value ?: @"";
                           [strongSelf triggerSearchWithOffset:0 append:0];
                           [strongSelf rebuildFilterBarIfNeeded];
                         }];
}

- (void)onCodecFilterTapped {
  NSArray<PRFilterPickerItem *> *items = [self codecPickerItems];
  __weak typeof(self) weakSelf = self;
  [self presentPickerWithTitle:@"Codec"
                         items:items
                    showSearch:NO
                    headerNote:nil
                         block:^(PRFilterPickerItem *item) {
                           PRExploreViewController *strongSelf = weakSelf;
                           if (!strongSelf) return;
                           strongSelf.activeCodec = item.value ?: @"";
                           [strongSelf triggerSearchWithOffset:0 append:0];
                           [strongSelf rebuildFilterBarIfNeeded];
                         }];
}

- (void)onBitrateFilterTapped {
  NSArray<PRFilterPickerItem *> *items = [self bitratePickerItems];
  __weak typeof(self) weakSelf = self;
  [self presentPickerWithTitle:@"Minimum Bitrate"
                         items:items
                    showSearch:NO
                    headerNote:@"Tap active value to clear to Any"
                         block:^(PRFilterPickerItem *item) {
                           PRExploreViewController *strongSelf = weakSelf;
                           if (!strongSelf) return;
                           NSInteger chosen = item.value ? [item.value integerValue] : 0;
                           if (chosen == strongSelf.bitrateMin) {
                             chosen = 0;
                           }
                           strongSelf.bitrateMin = chosen;
                           [strongSelf triggerSearchWithOffset:0 append:0];
                           [strongSelf rebuildFilterBarIfNeeded];
                         }];
}

- (void)onVotesFilterTapped {
  NSArray<NSNumber *> *values = @[@0, @50, @200, @500, @1000];
  NSMutableArray<PRFilterPickerItem *> *items = [NSMutableArray array];
  for (NSNumber *num in values) {
    NSInteger v = num.integerValue;
    PRFilterPickerItem *item = [[PRFilterPickerItem alloc] init];
    item.title = v == 0 ? @"Any votes" : [NSString stringWithFormat:@"%ld+ votes", (long)v];
    item.value = item.title;
    item.selected = (self.votesMin == v);
    [items addObject:item];
  }
  __weak typeof(self) weakSelf = self;
  [self presentPickerWithTitle:@"Minimum Votes"
                         items:items
                    showSearch:NO
                    headerNote:@"Tap active value to clear to Any"
                         block:^(PRFilterPickerItem *item) {
                           PRExploreViewController *strongSelf = weakSelf;
                           if (!strongSelf) return;
                           NSInteger chosen = 0;
                           if ([item.title isEqualToString:@"50+ votes"]) chosen = 50;
                           else if ([item.title isEqualToString:@"200+ votes"]) chosen = 200;
                           else if ([item.title isEqualToString:@"500+ votes"]) chosen = 500;
                           else if ([item.title isEqualToString:@"1000+ votes"]) chosen = 1000;
                           strongSelf.votesMin = (chosen == strongSelf.votesMin) ? 0 : chosen;
                           [strongSelf triggerSearchWithOffset:0 append:0];
                           [strongSelf rebuildFilterBarIfNeeded];
                         }];
}

- (void)onSortFilterTapped {
  NSArray<PRFilterPickerItem *> *items = [self sortPickerItems];
  __weak typeof(self) weakSelf = self;
  [self presentPickerWithTitle:@"Sort Order"
                         items:items
                    showSearch:NO
                    headerNote:nil
                         block:^(PRFilterPickerItem *item) {
                           PRExploreViewController *strongSelf = weakSelf;
                           if (!strongSelf) return;
                           strongSelf.activeOrder =
                               (item.value.length > 0) ? item.value : @"votes";
                           [strongSelf triggerSearchWithOffset:0 append:0];
                           [strongSelf rebuildFilterBarIfNeeded];
                         }];
}

- (void)onHttpsToggleTapped {
  self.httpsOnly = !self.httpsOnly;
  [self triggerSearchWithOffset:0 append:0];
  [self rebuildFilterBarIfNeeded];
}

- (void)onSyncCatalogTapped {
  pradio_ios_refresh_catalog();
  [self rebuildFilterBarIfNeeded];
}

- (void)onClearFiltersTapped {
  [NSObject cancelPreviousPerformRequestsWithTarget:self
                                          selector:@selector(performCurrentFilterSearch)
                                            object:nil];
  [self resetFilters];
  [self triggerSearchWithOffset:0 append:0];
  [self rebuildFilterBarIfNeeded];
}

- (void)triggerSearchWithOffset:(int)offset append:(int)append {
  NSString *query = self.currentQuery ?: @"";
  NSString *tag = self.activeTag ?: @"";
  NSString *country = self.activeCountry ?: @"";
  NSString *countryCode = self.activeCountryCode ?: @"";
  NSString *language = self.activeLanguage ?: @"";
  NSString *codec = self.activeCodec ?: @"";
  NSString *order = self.activeOrder.length > 0 ? self.activeOrder : @"votes";
  const char *qC = query.length > 0 ? query.UTF8String : "";
  const char *tC = tag.length > 0 ? tag.UTF8String : "";
  const char *cC = country.length > 0 ? country.UTF8String : "";
  const char *ccC = countryCode.length > 0 ? countryCode.UTF8String : "";
  const char *lC = language.length > 0 ? language.UTF8String : "";
  const char *coC = codec.length > 0 ? codec.UTF8String : "";
  const char *oC = order.UTF8String;
  pradio_ios_search_directory_v2(qC, tC, cC, ccC, lC, coC, (int)self.bitrateMin,
                                 (int)self.votesMin, self.httpsOnly ? 1 : 0, oC, offset, 60, append);
}

- (void)performCurrentFilterSearch {
  self.currentQuery = self.searchBar.text ?: @"";
  [self triggerSearchWithOffset:0 append:0];
  [self rebuildFilterBarIfNeeded];
}

#pragma mark UISearchBarDelegate

- (void)searchBarSearchButtonClicked:(UISearchBar *)searchBar {
  [searchBar resignFirstResponder];
  [NSObject cancelPreviousPerformRequestsWithTarget:self
                                          selector:@selector(performCurrentFilterSearch)
                                            object:nil];
  self.currentQuery = searchBar.text ?: @"";
  [self triggerSearchWithOffset:0 append:0];
  [self rebuildFilterBarIfNeeded];
}

- (void)searchBar:(UISearchBar *)searchBar textDidChange:(NSString *)searchText {
  (void)searchText;
  self.currentQuery = searchBar.text ?: @"";
  [NSObject cancelPreviousPerformRequestsWithTarget:self
                                          selector:@selector(performCurrentFilterSearch)
                                            object:nil];
  [self performSelector:@selector(performCurrentFilterSearch)
             withObject:nil
             afterDelay:0.3];
  [self rebuildFilterBarIfNeeded];
}

- (void)applyState:(NSDictionary *)state {
  NSArray *res = [state[@"directory_results"] isKindOfClass:[NSArray class]]
                     ? state[@"directory_results"]
                     : @[];
  BOOL loading = [state[@"directory_loading"] isKindOfClass:[NSNumber class]] &&
                 [state[@"directory_loading"] boolValue];
  BOOL hasMore = [state[@"directory_has_more"] isKindOfClass:[NSNumber class]] &&
                 [state[@"directory_has_more"] boolValue];
  NSString *err = [state[@"directory_error"] isKindOfClass:[NSString class]]
                      ? state[@"directory_error"]
                      : @"";
  BOOL syncing = [state[@"catalog_syncing"] isKindOfClass:[NSNumber class]] &&
                 [state[@"catalog_syncing"] boolValue];
  NSInteger progress = [state[@"catalog_progress"] isKindOfClass:[NSNumber class]]
                           ? [state[@"catalog_progress"] integerValue]
                           : 0;
  NSInteger catalogCount = [state[@"catalog_count"] isKindOfClass:[NSNumber class]]
                               ? [state[@"catalog_count"] integerValue]
                               : 0;
  NSString *catalogErr = [state[@"catalog_error"] isKindOfClass:[NSString class]]
                             ? state[@"catalog_error"]
                             : @"";

  BOOL resultsChanged = (res.count != self.results.count);
  if (!resultsChanged) {
    for (NSUInteger i = 0; i < res.count; i++) {
      NSDictionary *a = res[i];
      NSDictionary *b = self.results[i];
      if (![a[@"id"] isEqual:b[@"id"]]) {
        resultsChanged = YES;
        break;
      }
    }
  }
  BOOL loadStateChanged = (loading != self.directoryLoading);
  BOOL reloadNeeded =
      resultsChanged || (hasMore != self.directoryHasMore) || loadStateChanged;

  self.results = res;
  self.directoryHasMore = hasMore;
  self.directoryLoading = loading;
  self.catalogSyncing = syncing;
  self.catalogProgress = progress;
  self.catalogCount = catalogCount;

  self.countries = [state[@"directory_countries"] isKindOfClass:[NSArray class]]
                       ? state[@"directory_countries"]
                       : @[];
  self.languages = [state[@"directory_languages"] isKindOfClass:[NSArray class]]
                       ? state[@"directory_languages"]
                       : @[];
  self.tags = [state[@"directory_tags"] isKindOfClass:[NSArray class]]
                  ? state[@"directory_tags"]
                  : @[];

  NSString *status = @"";
  UIColor *statusColor = [UIColor secondaryLabelColor];
  if (loading && res.count == 0) {
    status = @"Loading stations from radio-browser.info...";
  } else if (err.length > 0) {
    status = [NSString stringWithFormat:@"Error: %@", err];
    statusColor = [UIColor systemRedColor];
  } else if (syncing) {
    if (res.count == 0) {
      status = [NSString stringWithFormat:@"Syncing full catalog (%ld stations so far)...",
                                          (long)progress];
    } else {
      status =
          [NSString stringWithFormat:@"Showing %lu station(s) | Catalog: %ld stations (syncing...)",
                                     (unsigned long)res.count, (long)catalogCount];
    }
  } else if (catalogCount > 0) {
    status = [NSString stringWithFormat:@"Showing %lu station(s) | Catalog: %ld",
                                        (unsigned long)res.count, (long)catalogCount];
  } else if (catalogErr.length > 0) {
    status = [NSString stringWithFormat:@"Error: %@", catalogErr];
    statusColor = [UIColor systemRedColor];
  } else {
    status = [NSString stringWithFormat:@"%lu station(s) listed",
                                        (unsigned long)res.count];
  }
  NSString *filterSummary = [self activeFiltersSummary];
  if (filterSummary.length > 0) {
    status = [NSString stringWithFormat:@"%@ | %@", status, filterSummary];
  }
  if (![status isEqualToString:(self.lastStatusText ?: @"")]) {
    self.lastStatusText = status;
    self.statusLabel.text = status;
  }
  self.statusLabel.textColor = statusColor;

  [self rebuildFilterBarIfNeeded];
  if (reloadNeeded) {
    [self.tableView reloadData];
  }
}

#pragma mark UITableViewDataSource / Delegate

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section {
  (void)tableView;
  (void)section;
  return (NSInteger)self.results.count + (self.directoryHasMore ? 1 : 0);
}

- (UITableViewCell *)tableView:(UITableView *)tableView
         cellForRowAtIndexPath:(NSIndexPath *)indexPath {
  NSUInteger row = (NSUInteger)indexPath.row;
  if (row >= self.results.count) {
    static NSString *loadMoreId = @"ExploreLoadMoreCell";
    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:loadMoreId];
    if (!cell) {
      cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault
                                     reuseIdentifier:loadMoreId];
      cell.textLabel.font = [UIFont systemFontOfSize:15.0 weight:UIFontWeightSemibold];
      cell.textLabel.textColor = PRAccentColor();
      cell.textLabel.textAlignment = NSTextAlignmentCenter;
    }
    cell.textLabel.text = self.directoryLoading ? @"Loading more stations..."
                                                : @"Load more stations (+60)";
    cell.selectionStyle = self.directoryLoading ? UITableViewCellSelectionStyleNone
                                                : UITableViewCellSelectionStyleDefault;
    cell.accessoryView = nil;
    return cell;
  }

  static NSString *cellId = @"ExploreStationCell";
  UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:cellId];
  if (!cell) {
    cell =
        [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:cellId];
  }
  NSDictionary *st = self.results[row];
  cell.textLabel.text = st[@"name"] ?: @"Station";
  NSString *codec = st[@"codec"] ?: @"Stream";
  NSNumber *bitrate = [st[@"bitrate"] isKindOfClass:[NSNumber class]] ? st[@"bitrate"] : @0;
  NSString *country = st[@"country"] ?: @"Global";
  if (country.length == 0) country = @"Global";
  NSNumber *votes = [st[@"votes"] isKindOfClass:[NSNumber class]] ? st[@"votes"] : @0;
  cell.detailTextLabel.text = [NSString stringWithFormat:@"%@ • %@ kbps • %@ • %@ votes",
                                                         codec, bitrate, country, votes];
  cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  cell.selectionStyle = UITableViewCellSelectionStyleDefault;

  UIButton *saveBtn = PRMakePillButton(@"+ Save",
                                       [UIColor tertiarySystemFillColor],
                                       [UIColor labelColor]);
  saveBtn.frame = CGRectMake(0, 0, 78, 34);
  saveBtn.tag = (NSInteger)row;
  saveBtn.contentEdgeInsets = UIEdgeInsetsMake(6.0, 10.0, 6.0, 10.0);
  [saveBtn addTarget:self
               action:@selector(onSaveResultTapped:)
     forControlEvents:UIControlEventTouchUpInside];
  cell.accessoryView = saveBtn;
  return cell;
}

- (void)onSaveResultTapped:(UIButton *)sender {
  NSInteger idx = sender.tag;
  if (idx >= 0 && (NSUInteger)idx < self.results.count) {
    pradio_ios_save_directory_station((int)idx, NULL);
  }
}

- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  NSUInteger row = (NSUInteger)indexPath.row;
  if (row >= self.results.count) {
    if (self.directoryHasMore && !self.directoryLoading) {
      [self triggerSearchWithOffset:(int)self.results.count append:1];
    }
    return;
  }
  NSDictionary *st = self.results[row];
  NSString *name = st[@"name"] ?: @"Station";
  NSString *streamURL = st[@"stream_url"] ?: @"";
  NSString *country = st[@"country"] ?: @"";
  if (streamURL.length > 0) {
    pradio_ios_play_stream(name.UTF8String, streamURL.UTF8String, country.UTF8String);
  }
}

@end

#pragma mark - AI Monitor View Controller

@interface PRAiMonitorViewController : PRStateViewController
@property(nonatomic, strong) UIScrollView *scrollView;
@property(nonatomic, strong) UIStackView *contentStack;
@property(nonatomic, strong) UIProgressView *noveltyProgress;
@property(nonatomic, strong) UILabel *noveltyLabel;
@property(nonatomic, strong) UISegmentedControl *modeControl;
@property(nonatomic, strong) UISwitch *autoSwitch;
@property(nonatomic, strong) UIButton *checkNowButton;
@property(nonatomic, strong) UIButton *switchUniqueButton;
@property(nonatomic, strong) UILabel *telemetryLabel;
@property(nonatomic, strong) UILabel *vaultLabel;
@property(nonatomic, strong) UILabel *lastDecisionLabel;
@property(nonatomic, strong) UIButton *identifyButton;
@property(nonatomic, strong) UIButton *clearVaultButton;
@property(nonatomic, strong) UIStackView *decisionsStack;
@property(nonatomic, strong) UIStackView *probesStack;
@property(nonatomic, strong) UILabel *probesHeading;
@property(nonatomic, copy) NSDictionary *stateSnapshot;
@property(nonatomic, strong) NSArray *lastRecentDecisions;
@property(nonatomic, strong) NSArray *lastProbes;
@property(nonatomic, assign) BOOL decisionsInitialized;
@property(nonatomic, assign) BOOL probesInitialized;
@end

@implementation PRAiMonitorViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = @"AI Monitor";
  self.view.backgroundColor = PRGroupedBackgroundColor();

  self.scrollView = [[UIScrollView alloc] init];
  self.scrollView.translatesAutoresizingMaskIntoConstraints = NO;
  self.scrollView.alwaysBounceVertical = YES;
  [self.view addSubview:self.scrollView];

  self.contentStack = [[UIStackView alloc] init];
  self.contentStack.translatesAutoresizingMaskIntoConstraints = NO;
  self.contentStack.axis = UILayoutConstraintAxisVertical;
  self.contentStack.spacing = 14.0;
  self.contentStack.alignment = UIStackViewAlignmentFill;
  [self.scrollView addSubview:self.contentStack];

  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [self.scrollView.topAnchor constraintEqualToAnchor:safe.topAnchor],
    [self.scrollView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
    [self.scrollView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.scrollView.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
    [self.contentStack.topAnchor constraintEqualToAnchor:self.scrollView.contentLayoutGuide.topAnchor constant:14.0],
    [self.contentStack.bottomAnchor constraintEqualToAnchor:self.scrollView.contentLayoutGuide.bottomAnchor constant:-24.0],
    [self.contentStack.centerXAnchor constraintEqualToAnchor:self.scrollView.frameLayoutGuide.centerXAnchor],
    [self.contentStack.leadingAnchor constraintGreaterThanOrEqualToAnchor:self.scrollView.frameLayoutGuide.leadingAnchor constant:16.0],
    [self.contentStack.trailingAnchor constraintLessThanOrEqualToAnchor:self.scrollView.frameLayoutGuide.trailingAnchor constant:-16.0],
    [self.contentStack.widthAnchor constraintLessThanOrEqualToConstant:720.0],
  ]];
  NSLayoutConstraint *fillWidth = [self.contentStack.widthAnchor
      constraintEqualToAnchor:self.scrollView.frameLayoutGuide.widthAnchor
                     constant:-32.0];
  fillWidth.priority = UILayoutPriorityDefaultHigh - 1;
  fillWidth.active = YES;

  UILabel *heading = PRMakeLabel([UIFont systemFontOfSize:24.0 weight:UIFontWeightBold],
                                 [UIColor labelColor]);
  heading.text = @"Uniqueness & AI Agent";
  [self.contentStack addArrangedSubview:heading];

  [self buildControlCard];
  [self buildTelemetryCard];
  [self buildVaultCard];
  [self buildDecisionsCard];
  [self buildProbesCard];
}

- (void)buildControlCard {
  UIView *card = PRMakeCardView();
  UIStackView *stack = [[UIStackView alloc] init];
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  stack.axis = UILayoutConstraintAxisVertical;
  stack.spacing = 12.0;
  [card addSubview:stack];
  [NSLayoutConstraint activateConstraints:@[
    [stack.topAnchor constraintEqualToAnchor:card.topAnchor constant:14.0],
    [stack.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-14.0],
    [stack.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16.0],
    [stack.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16.0],
  ]];

  self.noveltyLabel = PRMakeLabel([UIFont systemFontOfSize:15.0 weight:UIFontWeightSemibold],
                                  [UIColor labelColor]);
  self.noveltyLabel.text = @"Novelty: --%";

  self.noveltyProgress = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
  self.noveltyProgress.translatesAutoresizingMaskIntoConstraints = NO;
  self.noveltyProgress.progressTintColor = PRUniqueColor();
  [self.noveltyProgress.heightAnchor constraintEqualToConstant:8.0].active = YES;

  self.modeControl = [[UISegmentedControl alloc] initWithItems:@[ @"Off", @"Algo", @"LLM", @"Hybrid" ]];
  self.modeControl.translatesAutoresizingMaskIntoConstraints = NO;
  [self.modeControl addTarget:self
                        action:@selector(onModeChanged:)
              forControlEvents:UIControlEventValueChanged];

  UIStackView *switchRow = [[UIStackView alloc] init];
  switchRow.axis = UILayoutConstraintAxisHorizontal;
  switchRow.alignment = UIStackViewAlignmentCenter;
  switchRow.spacing = 10.0;
  UILabel *swLabel = PRMakeLabel([UIFont systemFontOfSize:15.0 weight:UIFontWeightMedium],
                                 [UIColor labelColor]);
  swLabel.text = @"Auto-Switch";
  self.autoSwitch = [[UISwitch alloc] init];
  self.autoSwitch.translatesAutoresizingMaskIntoConstraints = NO;
  [self.autoSwitch addTarget:self
                      action:@selector(onAutoSwitchChanged:)
            forControlEvents:UIControlEventValueChanged];
  [switchRow addArrangedSubview:swLabel];
  [switchRow addArrangedSubview:self.autoSwitch];

  UIStackView *btnRow = [[UIStackView alloc] init];
  btnRow.axis = UILayoutConstraintAxisHorizontal;
  btnRow.spacing = 10.0;
  btnRow.distribution = UIStackViewDistributionFillEqually;

  self.checkNowButton = PRMakePillButton(@"Check Now", PRAccentColor(), [UIColor whiteColor]);
  [self.checkNowButton addTarget:self
                          action:@selector(onCheckNowTapped)
                forControlEvents:UIControlEventTouchUpInside];

  self.switchUniqueButton = PRMakePillButton(@"Switch Unique",
                                             [UIColor tertiarySystemFillColor],
                                             [UIColor labelColor]);
  [self.switchUniqueButton addTarget:self
                              action:@selector(onSwitchUniqueTapped)
                    forControlEvents:UIControlEventTouchUpInside];

  [btnRow addArrangedSubview:self.checkNowButton];
  [btnRow addArrangedSubview:self.switchUniqueButton];

  [stack addArrangedSubview:self.noveltyLabel];
  [stack addArrangedSubview:self.noveltyProgress];
  [stack addArrangedSubview:self.modeControl];
  [stack addArrangedSubview:switchRow];
  [stack addArrangedSubview:btnRow];

  [self.contentStack addArrangedSubview:card];
}

- (void)buildTelemetryCard {
  UIView *card = PRMakeCardView();
  UIStackView *stack = [[UIStackView alloc] init];
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  stack.axis = UILayoutConstraintAxisVertical;
  stack.spacing = 8.0;
  [card addSubview:stack];
  [NSLayoutConstraint activateConstraints:@[
    [stack.topAnchor constraintEqualToAnchor:card.topAnchor constant:14.0],
    [stack.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-14.0],
    [stack.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16.0],
    [stack.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16.0],
  ]];

  UILabel *title = PRMakeLabel([UIFont systemFontOfSize:17.0 weight:UIFontWeightBold],
                               [UIColor labelColor]);
  title.text = @"Acoustic Telemetry";

  self.telemetryLabel = PRMakeLabel([UIFont monospacedSystemFontOfSize:12.5 weight:UIFontWeightRegular],
                                    [UIColor secondaryLabelColor]);
  self.telemetryLabel.text = @"Awaiting live audio window...";

  [stack addArrangedSubview:title];
  [stack addArrangedSubview:self.telemetryLabel];
  [self.contentStack addArrangedSubview:card];
}

- (void)buildVaultCard {
  UIView *card = PRMakeCardView();
  UIStackView *stack = [[UIStackView alloc] init];
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  stack.axis = UILayoutConstraintAxisVertical;
  stack.spacing = 10.0;
  [card addSubview:stack];
  [NSLayoutConstraint activateConstraints:@[
    [stack.topAnchor constraintEqualToAnchor:card.topAnchor constant:14.0],
    [stack.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-14.0],
    [stack.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16.0],
    [stack.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16.0],
  ]];

  UILabel *title = PRMakeLabel([UIFont systemFontOfSize:17.0 weight:UIFontWeightBold],
                               [UIColor labelColor]);
  title.text = @"Fingerprint Vault & Audio ID";

  self.vaultLabel = PRMakeLabel([UIFont systemFontOfSize:13.5 weight:UIFontWeightRegular],
                                [UIColor secondaryLabelColor]);
  self.vaultLabel.text = @"Stored Blocks: 0 | Landmarks: 0";

  self.lastDecisionLabel = PRMakeLabel([UIFont systemFontOfSize:13.5 weight:UIFontWeightRegular],
                                       [UIColor secondaryLabelColor]);
  self.lastDecisionLabel.text = @"Last Verdict: awaiting window";

  UIStackView *btnRow = [[UIStackView alloc] init];
  btnRow.axis = UILayoutConstraintAxisHorizontal;
  btnRow.spacing = 10.0;
  btnRow.distribution = UIStackViewDistributionFillEqually;

  self.identifyButton = PRMakePillButton(@"Identify Song", PRAccentColor(), [UIColor whiteColor]);
  [self.identifyButton addTarget:self
                          action:@selector(onIdentifyTapped)
                forControlEvents:UIControlEventTouchUpInside];

  self.clearVaultButton = PRMakePillButton(@"Clear Vault",
                                           [UIColor tertiarySystemFillColor],
                                           [UIColor systemRedColor]);
  [self.clearVaultButton addTarget:self
                             action:@selector(onClearVaultTapped)
                   forControlEvents:UIControlEventTouchUpInside];

  [btnRow addArrangedSubview:self.identifyButton];
  [btnRow addArrangedSubview:self.clearVaultButton];

  [stack addArrangedSubview:title];
  [stack addArrangedSubview:self.vaultLabel];
  [stack addArrangedSubview:self.lastDecisionLabel];
  [stack addArrangedSubview:btnRow];
  [self.contentStack addArrangedSubview:card];
}

- (void)buildDecisionsCard {
  UIView *card = PRMakeCardView();
  self.decisionsStack = [[UIStackView alloc] init];
  self.decisionsStack.translatesAutoresizingMaskIntoConstraints = NO;
  self.decisionsStack.axis = UILayoutConstraintAxisVertical;
  self.decisionsStack.spacing = 6.0;
  [card addSubview:self.decisionsStack];
  [NSLayoutConstraint activateConstraints:@[
    [self.decisionsStack.topAnchor constraintEqualToAnchor:card.topAnchor constant:14.0],
    [self.decisionsStack.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-14.0],
    [self.decisionsStack.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16.0],
    [self.decisionsStack.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16.0],
  ]];
  [self.contentStack addArrangedSubview:card];
}

- (void)buildProbesCard {
  UIView *card = PRMakeCardView();
  self.probesStack = [[UIStackView alloc] init];
  self.probesStack.translatesAutoresizingMaskIntoConstraints = NO;
  self.probesStack.axis = UILayoutConstraintAxisVertical;
  self.probesStack.spacing = 8.0;
  [card addSubview:self.probesStack];
  [NSLayoutConstraint activateConstraints:@[
    [self.probesStack.topAnchor constraintEqualToAnchor:card.topAnchor constant:14.0],
    [self.probesStack.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-14.0],
    [self.probesStack.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16.0],
    [self.probesStack.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16.0],
  ]];
  [self.contentStack addArrangedSubview:card];
}

- (void)applyState:(NSDictionary *)state {
  self.stateSnapshot = state;
  double novelty = [state[@"novelty_score"] isKindOfClass:[NSNumber class]]
                       ? [state[@"novelty_score"] doubleValue]
                       : 0.0;
  NSString *heuristic = state[@"heuristic_type"] ?: @"unknown";
  int pct = (int)lround(novelty * 100.0);
  self.noveltyLabel.text = [NSString stringWithFormat:@"Novelty: %d%% • Type: %@", pct, heuristic];
  self.noveltyProgress.progress = (float)novelty;
  self.noveltyProgress.progressTintColor = (novelty >= 0.68) ? PRUniqueColor() : PRWarningColor();

  NSDictionary *settings = [state[@"settings"] isKindOfClass:[NSDictionary class]]
                               ? state[@"settings"]
                               : nil;
  NSDictionary *uniq = [settings[@"uniqueness"] isKindOfClass:[NSDictionary class]]
                           ? settings[@"uniqueness"]
                           : nil;
  NSString *mode = [uniq[@"mode"] isKindOfClass:[NSString class]] ? uniq[@"mode"] : @"algorithmic";
  if ([mode isEqualToString:@"off"]) {
    self.modeControl.selectedSegmentIndex = 0;
  } else if ([mode isEqualToString:@"llm"]) {
    self.modeControl.selectedSegmentIndex = 2;
  } else if ([mode isEqualToString:@"hybrid"]) {
    self.modeControl.selectedSegmentIndex = 3;
  } else {
    self.modeControl.selectedSegmentIndex = 1;
  }
  BOOL autoSw = [uniq[@"auto_switch_enabled"] isKindOfClass:[NSNumber class]] &&
                [uniq[@"auto_switch_enabled"] boolValue];
  self.autoSwitch.on = autoSw;

  NSNumber *vaultBlocks = [state[@"vault_blocks"] isKindOfClass:[NSNumber class]] ? state[@"vault_blocks"] : @0;
  NSNumber *vaultLandmarks = [state[@"vault_landmarks"] isKindOfClass:[NSNumber class]] ? state[@"vault_landmarks"] : @0;
  NSNumber *maxBlocks = [uniq[@"max_fingerprint_blocks"] isKindOfClass:[NSNumber class]]
                            ? uniq[@"max_fingerprint_blocks"]
                            : @8000;
  self.vaultLabel.text = [NSString stringWithFormat:@"Stored Blocks: %@ / %@ • Landmarks: %@",
                                                    vaultBlocks, maxBlocks, vaultLandmarks];

  NSDictionary *lastDec = [state[@"last_decision"] isKindOfClass:[NSDictionary class]]
                              ? state[@"last_decision"]
                              : nil;
  if (lastDec && [lastDec[@"decided_epoch_ms"] isKindOfClass:[NSNumber class]] &&
      [lastDec[@"decided_epoch_ms"] longLongValue] > 0) {
    BOOL isUnique = [lastDec[@"is_unique"] isKindOfClass:[NSNumber class]] &&
                    [lastDec[@"is_unique"] boolValue];
    double conf = [lastDec[@"confidence"] isKindOfClass:[NSNumber class]]
                      ? [lastDec[@"confidence"] doubleValue]
                      : 0.0;
    NSString *reason = lastDec[@"reason"] ?: @"";
    NSString *source = lastDec[@"source"] ?: @"";
    self.lastDecisionLabel.text =
        [NSString stringWithFormat:@"Last Verdict: %@ (%d%% conf, %@) — %@",
                                   isUnique ? @"UNIQUE" : @"NON-UNIQUE",
                                   (int)lround(conf * 100.0), source, reason];
    self.lastDecisionLabel.textColor = isUnique ? PRUniqueColor() : PRWarningColor();
  } else {
    self.lastDecisionLabel.text = @"Last Verdict: awaiting window";
    self.lastDecisionLabel.textColor = [UIColor secondaryLabelColor];
  }

  BOOL identifying = [state[@"audio_id_in_flight"] isKindOfClass:[NSNumber class]] &&
                     [state[@"audio_id_in_flight"] boolValue];
  [self.identifyButton setTitle:(identifying ? @"Identifying..." : @"Identify Song")
                       forState:UIControlStateNormal];
  BOOL checkingAI = [state[@"llm_check_in_flight"] isKindOfClass:[NSNumber class]] &&
                    [state[@"llm_check_in_flight"] boolValue];
  [self.checkNowButton setTitle:(checkingAI ? @"Checking..." : @"Check AI")
                    forState:UIControlStateNormal];

  // Rebuild recent decisions list only when changed.
  NSArray *recent = [state[@"recent_decisions"] isKindOfClass:[NSArray class]]
                        ? state[@"recent_decisions"]
                        : @[];
  if (!self.decisionsInitialized || ![recent isEqual:self.lastRecentDecisions]) {
    self.decisionsInitialized = YES;
    self.lastRecentDecisions = recent;
    for (UIView *v in [self.decisionsStack.arrangedSubviews copy]) {
      [self.decisionsStack removeArrangedSubview:v];
      [v removeFromSuperview];
    }
    UILabel *decTitle = PRMakeLabel([UIFont systemFontOfSize:17.0 weight:UIFontWeightBold],
                                    [UIColor labelColor]);
    decTitle.text = @"Recent Decisions";
    [self.decisionsStack addArrangedSubview:decTitle];

    if (recent.count == 0) {
      UILabel *empty = PRMakeLabel([UIFont systemFontOfSize:13.0 weight:UIFontWeightRegular],
                                   [UIColor tertiaryLabelColor]);
      empty.text = @"No AI uniqueness decisions yet.";
      [self.decisionsStack addArrangedSubview:empty];
    } else {
      NSUInteger start = recent.count > 6 ? recent.count - 6 : 0;
      for (NSUInteger i = start; i < recent.count; i++) {
        NSDictionary *d = recent[i];
        BOOL u = [d[@"is_unique"] isKindOfClass:[NSNumber class]] && [d[@"is_unique"] boolValue];
        double c = [d[@"confidence"] isKindOfClass:[NSNumber class]] ? [d[@"confidence"] doubleValue] : 0.0;
        NSString *src = d[@"source"] ?: @"";
        NSString *reason = d[@"reason"] ?: @"";
        UILabel *row = PRMakeLabel([UIFont systemFontOfSize:12.5 weight:UIFontWeightRegular],
                                   [UIColor secondaryLabelColor]);
        row.text = [NSString stringWithFormat:@"• %@ %d%% [%@] %@",
                                              u ? @"UNIQUE" : @"NON-UNIQUE",
                                              (int)lround(c * 100.0), src, reason];
        [self.decisionsStack addArrangedSubview:row];
      }
    }
  }

  // Rebuild probe candidates list only when changed.
  NSArray *probes = [state[@"probe_results"] isKindOfClass:[NSArray class]]
                        ? state[@"probe_results"]
                        : @[];
  if (!self.probesInitialized || ![probes isEqual:self.lastProbes]) {
    self.probesInitialized = YES;
    self.lastProbes = probes;
    for (UIView *v in [self.probesStack.arrangedSubviews copy]) {
      [self.probesStack removeArrangedSubview:v];
      [v removeFromSuperview];
    }
    UILabel *probesTitle = PRMakeLabel([UIFont systemFontOfSize:17.0 weight:UIFontWeightBold],
                                       [UIColor labelColor]);
    probesTitle.text = [NSString stringWithFormat:@"Probe Candidates (%lu)", (unsigned long)probes.count];
    [self.probesStack addArrangedSubview:probesTitle];

    if (probes.count == 0) {
      UILabel *empty = PRMakeLabel([UIFont systemFontOfSize:13.0 weight:UIFontWeightRegular],
                                   [UIColor tertiaryLabelColor]);
      empty.text = @"Background prober evaluates other stations in your active folder.";
      [self.probesStack addArrangedSubview:empty];
    } else {
      NSInteger idx = 0;
      for (NSDictionary *pr in probes) {
        UIStackView *row = [[UIStackView alloc] init];
        row.axis = UILayoutConstraintAxisHorizontal;
        row.alignment = UIStackViewAlignmentCenter;
        row.spacing = 10.0;

        BOOL reachable = [pr[@"reachable"] isKindOfClass:[NSNumber class]] && [pr[@"reachable"] boolValue];
        double nov = [pr[@"novelty_score"] isKindOfClass:[NSNumber class]] ? [pr[@"novelty_score"] doubleValue] : 0.0;
        NSString *sname = pr[@"station_name"] ?: @"Station";
        NSString *htype = pr[@"heuristic_type"] ?: @"unknown";
        NSString *icy = pr[@"icy_title"] ?: @"";
        NSString *err = pr[@"error"] ?: @"";

        UILabel *info = PRMakeLabel([UIFont systemFontOfSize:13.5 weight:UIFontWeightMedium],
                                    [UIColor labelColor]);
        NSString *detail = reachable
                               ? [NSString stringWithFormat:@"%@\nNovelty %d%% • %@%@",
                                                            sname, (int)lround(nov * 100.0), htype,
                                                            icy.length > 0
                                                                ? [NSString stringWithFormat:@" • %@", icy]
                                                                : @""]
                               : [NSString stringWithFormat:@"%@\nUnreachable: %@",
                                                            sname, err.length > 0 ? err : @"pending"];
        info.text = detail;
        [info setContentHuggingPriority:UILayoutPriorityDefaultLow - 10
                         forAxis:UILayoutConstraintAxisHorizontal];

        UIButton *tuneBtn = PRMakePillButton(@"Tune",
                                             [UIColor tertiarySystemFillColor],
                                             [UIColor labelColor]);
        tuneBtn.tag = idx;
        [tuneBtn addTarget:self
                     action:@selector(onProbeTuneTapped:)
           forControlEvents:UIControlEventTouchUpInside];

        [row addArrangedSubview:info];
        [row addArrangedSubview:tuneBtn];
        [self.probesStack addArrangedSubview:row];
        idx++;
      }
    }
  }
}

- (void)updateSettingsUniqueness:(void (^)(NSMutableDictionary *uniq))mutator {
  NSDictionary *settings = self.stateSnapshot[@"settings"];
  if (![settings isKindOfClass:[NSDictionary class]]) return;
  NSMutableDictionary *mutableSettings = [settings mutableCopy];
  NSMutableDictionary *uniq = [mutableSettings[@"uniqueness"] mutableCopy];
  if (!uniq) uniq = [NSMutableDictionary dictionary];
  mutator(uniq);
  mutableSettings[@"uniqueness"] = uniq;
  NSError *err = nil;
  NSData *data = [NSJSONSerialization dataWithJSONObject:mutableSettings options:0 error:&err];
  if (!err && data) {
    NSString *json = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (json.length > 0) {
      pradio_ios_update_settings_json(json.UTF8String);
    }
  }
}

- (void)onModeChanged:(UISegmentedControl *)sender {
  NSArray<NSString *> *modes = @[ @"off", @"algorithmic", @"llm", @"hybrid" ];
  NSInteger idx = sender.selectedSegmentIndex;
  if (idx < 0 || (NSUInteger)idx >= modes.count) return;
  NSString *mode = modes[(NSUInteger)idx];
  [self updateSettingsUniqueness:^(NSMutableDictionary *uniq) {
    uniq[@"mode"] = mode;
  }];
}

- (void)onAutoSwitchChanged:(UISwitch *)sender {
  BOOL enabled = sender.isOn;
  [self updateSettingsUniqueness:^(NSMutableDictionary *uniq) {
    uniq[@"auto_switch_enabled"] = @(enabled);
  }];
}

- (void)onCheckNowTapped {
  pradio_ios_check_uniqueness_now();
}

- (void)onSwitchUniqueTapped {
  pradio_ios_next_unique();
}

- (void)onIdentifyTapped {
  pradio_ios_identify_track();
}

- (void)onClearVaultTapped {
  pradio_ios_clear_vault();
}

- (void)onProbeTuneTapped:(UIButton *)sender {
  NSArray *probes = [self.stateSnapshot[@"probe_results"] isKindOfClass:[NSArray class]]
                        ? self.stateSnapshot[@"probe_results"]
                        : @[];
  if (sender.tag >= 0 && (NSUInteger)sender.tag < probes.count) {
    NSString *sid = probes[(NSUInteger)sender.tag][@"station_id"];
    if (sid.length > 0) {
      pradio_ios_play_station_id(sid.UTF8String);
    }
  }
}

@end

#pragma mark - Settings View Controller

@interface PRSettingsViewController : PRStateViewController <UITableViewDataSource, UITableViewDelegate>
@property(nonatomic, strong) UITableView *tableView;
@property(nonatomic, strong) NSDictionary *settings;
@property(nonatomic, strong) NSDictionary *fullState;
@end

@implementation PRSettingsViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = @"Settings";
  self.view.backgroundColor = PRGroupedBackgroundColor();

  self.tableView = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStyleInsetGrouped];
  self.tableView.translatesAutoresizingMaskIntoConstraints = NO;
  self.tableView.dataSource = self;
  self.tableView.delegate = self;
  [self.view addSubview:self.tableView];

  [NSLayoutConstraint activateConstraints:@[
    [self.tableView.topAnchor constraintEqualToAnchor:self.view.topAnchor],
    [self.tableView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
    [self.tableView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [self.tableView.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
  ]];
  if (self.settings != nil) {
    [self.tableView reloadData];
  }
}

- (void)applyState:(NSDictionary *)state {
  self.fullState = state;
  NSDictionary *s = [state[@"settings"] isKindOfClass:[NSDictionary class]]
                        ? state[@"settings"]
                        : @{};
  if (self.settings != nil && [s isEqual:self.settings]) {
    return;
  }
  BOOL wasNil = (self.settings == nil);
  self.settings = s;
  if (wasNil && self.isViewLoaded) {
    [self.tableView reloadData];
  } else {
    // Update visible cells in place instead of calling reloadData so any
    // in-flight UISwitch animation is never interrupted or re-tagged.
    [self refreshVisibleCells];
  }
}

#pragma mark Helpers

- (void)updateSettings:(void (^)(NSMutableDictionary *root))mutator {
  if (!self.settings) return;
  NSMutableDictionary *mutableSettings = [self.settings mutableCopy];
  mutator(mutableSettings);
  // Keep local state synchronously in sync so the next 100 ms tick sees equal
  // settings and skips refreshing the table mid-toggle.
  self.settings = [mutableSettings copy];
  NSError *err = nil;
  NSData *data = [NSJSONSerialization dataWithJSONObject:mutableSettings options:0 error:&err];
  if (!err && data) {
    NSString *json = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (json.length > 0) {
      pradio_ios_update_settings_json(json.UTF8String);
    }
  }
  [self refreshVisibleCells];
}

- (void)updateSubSection:(NSString *)sectionKey block:(void (^)(NSMutableDictionary *sub))mutator {
  [self updateSettings:^(NSMutableDictionary *root) {
    NSMutableDictionary *sub = [root[sectionKey] mutableCopy];
    if (!sub) sub = [NSMutableDictionary dictionary];
    mutator(sub);
    root[sectionKey] = sub;
  }];
}

- (void)showTextEditAlertTitle:(NSString *)title
                       current:(NSString *)current
                     secure:(BOOL)secure
                       onSave:(void (^)(NSString *value))onSave {
  UIAlertController *alert =
      [UIAlertController alertControllerWithTitle:title
                                          message:nil
                                   preferredStyle:UIAlertControllerStyleAlert];
  [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
    tf.text = current;
    tf.secureTextEntry = secure;
    tf.autocapitalizationType = UITextAutocapitalizationTypeNone;
    tf.autocorrectionType = UITextAutocorrectionTypeNo;
  }];
  [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
  [alert addAction:[UIAlertAction actionWithTitle:@"Save"
                                            style:UIAlertActionStyleDefault
                                          handler:^(UIAlertAction *action) {
    onSave(alert.textFields.firstObject.text ?: @"");
  }]];
  [self presentViewController:alert animated:YES completion:nil];
}

- (void)showPickerWithTitle:(NSString *)title
                   options:(NSArray<NSString *> *)options
              currentIndex:(NSInteger)currentIndex
                    onPick:(void (^)(NSInteger idx))onPick {
  UIAlertController *sheet =
      [UIAlertController alertControllerWithTitle:title
                                          message:nil
                                   preferredStyle:UIAlertControllerStyleActionSheet];
  for (NSUInteger i = 0; i < options.count; i++) {
    NSString *label = options[i];
    if ((NSInteger)i == currentIndex) {
      label = [NSString stringWithFormat:@"✓ %@", label];
    }
    [sheet addAction:[UIAlertAction actionWithTitle:label
                                              style:UIAlertActionStyleDefault
                                            handler:^(UIAlertAction *action) {
                                              (void)action;
                                              onPick((NSInteger)i);
                                            }]];
  }
  [sheet addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
  if (sheet.popoverPresentationController) {
    sheet.popoverPresentationController.sourceView = self.view;
    sheet.popoverPresentationController.sourceRect =
        CGRectMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds), 1, 1);
  }
  [self presentViewController:sheet animated:YES completion:nil];
}

- (void)configureSwitchCell:(UITableViewCell *)cell
                      title:(NSString *)title
                      value:(BOOL)value
                        tag:(NSInteger)tag {
  cell.selectionStyle = UITableViewCellSelectionStyleNone;
  cell.textLabel.text = title;
  cell.textLabel.textColor = [UIColor labelColor];
  UISwitch *sw = (UISwitch *)cell.accessoryView;
  if (![sw isKindOfClass:[UISwitch class]]) {
    sw = [[UISwitch alloc] init];
    [sw addTarget:self
           action:@selector(onSwitchChanged:)
 forControlEvents:UIControlEventValueChanged];
    cell.accessoryView = sw;
  }
  sw.tag = tag;
  if (sw.isOn != value) {
    sw.on = value;
  }
}

- (void)updateAudioFx:(void (^)(NSMutableDictionary *fx))mutator {
  [self updateSubSection:@"audio"
                   block:^(NSMutableDictionary *sub) {
                     NSMutableDictionary *fx =
                         [sub[@"fx"] isKindOfClass:[NSDictionary class]]
                             ? [sub[@"fx"] mutableCopy]
                             : [NSMutableDictionary dictionary];
                     mutator(fx);
                     sub[@"fx"] = fx;
                   }];
}

- (NSString *)displayNameForEqPreset:(NSString *)preset {
  if ([preset isEqualToString:@"bass_boost"]) return @"Bass Boost";
  if ([preset isEqualToString:@"vocal_radio"]) return @"Vocal / Radio";
  if ([preset isEqualToString:@"rock"]) return @"Rock";
  if ([preset isEqualToString:@"jazz"]) return @"Jazz";
  if ([preset isEqualToString:@"classical"]) return @"Classical";
  if ([preset isEqualToString:@"electronic"]) return @"Electronic";
  if ([preset isEqualToString:@"late_night"]) return @"Late Night";
  if ([preset isEqualToString:@"custom"]) return @"Custom";
  return @"Flat";
}

- (NSString *)displayNameForDrcMode:(NSString *)mode {
  if ([mode isEqualToString:@"gentle"]) return @"Gentle";
  if ([mode isEqualToString:@"night_strong"]) return @"Night Mode";
  return @"Off";
}

- (NSString *)displayNameForRecDuration:(NSInteger)sec {
  if (sec <= 0) return @"Unlimited";
  if (sec < 60) return [NSString stringWithFormat:@"%ld sec", (long)sec];
  return [NSString stringWithFormat:@"%ld min", (long)(sec / 60)];
}

- (void)refreshVisibleCells {
  if (!self.isViewLoaded || !self.tableView.window) return;
  for (NSIndexPath *ip in [self.tableView indexPathsForVisibleRows]) {
    UITableViewCell *cell = [self.tableView cellForRowAtIndexPath:ip];
    if (!cell) continue;
    NSUInteger sec = (NSUInteger)ip.section;
    NSUInteger row = (NSUInteger)ip.row;
    // Rebuild only non-switch cells; switch cells update in place so an
    // active UISwitch toggle animation is never disturbed.
    if (sec == 0 && (row == 0 || row == 4 || row == 6 || row == 8 || row == 10)) {
      [self refreshValueCell:cell atIndexPath:ip];
    } else if ((sec == 0 && (row == 1 || row == 2 || row == 3 || row == 5 || row == 7 || row == 9)) ||
               (sec == 1 && (row == 0 || row == 1 || row == 2)) ||
               (sec == 4 && (row == 0 || row == 1 || row == 2)) ||
               (sec == 5 && (row == 0 || row == 1 || row == 2 || row == 3))) {
      [self refreshSwitchCell:cell atIndexPath:ip];
    } else if ((sec == 1 && row == 3) || sec == 2 || sec == 3 ||
               (sec == 5 && row >= 4) || sec == 6 || sec == 7) {
      [self refreshValueCell:cell atIndexPath:ip];
    }
  }
}

- (void)refreshSwitchCell:(UITableViewCell *)cell atIndexPath:(NSIndexPath *)indexPath {
  NSDictionary *audio = self.settings[@"audio"] ?: @{};
  NSDictionary *fx = [audio[@"fx"] isKindOfClass:[NSDictionary class]] ? audio[@"fx"] : @{};
  NSDictionary *uniq = self.settings[@"uniqueness"] ?: @{};
  NSDictionary *tts = self.settings[@"tts"] ?: @{};
  NSDictionary *tr = self.settings[@"translation"] ?: @{};
  NSUInteger sec = (NSUInteger)indexPath.section;
  NSUInteger row = (NSUInteger)indexPath.row;
  if (sec == 0) {
    if (row == 1) {
      BOOL on = [audio[@"auto_reconnect"] isKindOfClass:[NSNumber class]] &&
                [audio[@"auto_reconnect"] boolValue];
      [self configureSwitchCell:cell title:@"Auto-Reconnect" value:on tag:100];
    } else if (row == 2) {
      BOOL on = [audio[@"background_playback"] isKindOfClass:[NSNumber class]] &&
                [audio[@"background_playback"] boolValue];
      [self configureSwitchCell:cell title:@"Background Playback" value:on tag:101];
    } else if (row == 3) {
      BOOL on = [audio[@"keep_screen_on"] isKindOfClass:[NSNumber class]] &&
                [audio[@"keep_screen_on"] boolValue];
      [self configureSwitchCell:cell title:@"Keep Screen On" value:on tag:102];
    } else if (row == 5) {
      BOOL on = [fx[@"eq_enabled"] isKindOfClass:[NSNumber class]] &&
                [fx[@"eq_enabled"] boolValue];
      [self configureSwitchCell:cell title:@"5-Band Equalizer" value:on tag:103];
    } else if (row == 7) {
      BOOL on = [fx[@"loudness_normalization"] isKindOfClass:[NSNumber class]] &&
                [fx[@"loudness_normalization"] boolValue];
      [self configureSwitchCell:cell title:@"Loudness Normalization (AGC)" value:on tag:104];
    } else if (row == 9) {
      BOOL on = ![fx[@"limiter_enabled"] isKindOfClass:[NSNumber class]] ||
                [fx[@"limiter_enabled"] boolValue];
      [self configureSwitchCell:cell title:@"Soft-Knee Peak Limiter" value:on tag:105];
    }
  } else if (sec == 1) {
    if (row == 0) {
      BOOL on = [uniq[@"silence_skip_enabled"] isKindOfClass:[NSNumber class]] &&
                [uniq[@"silence_skip_enabled"] boolValue];
      [self configureSwitchCell:cell title:@"Silence Auto-Skip" value:on tag:110];
    } else if (row == 1) {
      BOOL on = [uniq[@"data_saver_mode"] isKindOfClass:[NSNumber class]] &&
                [uniq[@"data_saver_mode"] boolValue];
      [self configureSwitchCell:cell title:@"Data Saver (ICY-only)" value:on tag:111];
    } else if (row == 2) {
      BOOL on = [uniq[@"background_probe_enabled"] isKindOfClass:[NSNumber class]] &&
                [uniq[@"background_probe_enabled"] boolValue];
      [self configureSwitchCell:cell title:@"Background Prober" value:on tag:112];
    }
  } else if (sec == 4) {
    if (row == 0) {
      BOOL on = [tts[@"enabled"] isKindOfClass:[NSNumber class]] &&
                [tts[@"enabled"] boolValue];
      [self configureSwitchCell:cell title:@"Enabled" value:on tag:140];
    } else if (row == 1) {
      BOOL on = [tts[@"announce_station"] isKindOfClass:[NSNumber class]] &&
                [tts[@"announce_station"] boolValue];
      [self configureSwitchCell:cell title:@"Speak Station" value:on tag:141];
    } else if (row == 2) {
      BOOL on = [tts[@"announce_track"] isKindOfClass:[NSNumber class]] &&
                [tts[@"announce_track"] boolValue];
      [self configureSwitchCell:cell title:@"Speak Track" value:on tag:142];
    }
  } else if (sec == 5) {
    if (row == 0) {
      BOOL on = [tr[@"enabled"] isKindOfClass:[NSNumber class]] && [tr[@"enabled"] boolValue];
      [self configureSwitchCell:cell title:@"Neural Translation" value:on tag:150];
    } else if (row == 1) {
      BOOL on = ![tr[@"translate_metadata"] isKindOfClass:[NSNumber class]] ||
                [tr[@"translate_metadata"] boolValue];
      [self configureSwitchCell:cell title:@"Translate Metadata" value:on tag:151];
    } else if (row == 2) {
      BOOL on = [tr[@"translate_stream"] isKindOfClass:[NSNumber class]] &&
                [tr[@"translate_stream"] boolValue];
      [self configureSwitchCell:cell title:@"Translate Stream Speech" value:on tag:152];
    } else if (row == 3) {
      BOOL on = ![tr[@"show_original"] isKindOfClass:[NSNumber class]] ||
                [tr[@"show_original"] boolValue];
      [self configureSwitchCell:cell title:@"Show Original Text" value:on tag:153];
    }
  }
}

- (void)refreshValueCell:(UITableViewCell *)cell atIndexPath:(NSIndexPath *)indexPath {
  NSDictionary *audio = self.settings[@"audio"] ?: @{};
  NSDictionary *fx = [audio[@"fx"] isKindOfClass:[NSDictionary class]] ? audio[@"fx"] : @{};
  NSDictionary *uniq = self.settings[@"uniqueness"] ?: @{};
  NSDictionary *llm = self.settings[@"llm"] ?: @{};
  NSDictionary *aid = self.settings[@"audio_id"] ?: @{};
  NSUInteger sec = (NSUInteger)indexPath.section;
  NSUInteger row = (NSUInteger)indexPath.row;
  if (sec == 0 && row == 0) {
    NSInteger buf = [audio[@"buffer_ms"] isKindOfClass:[NSNumber class]]
                        ? [audio[@"buffer_ms"] integerValue]
                        : 600;
    cell.detailTextLabel.text = [NSString stringWithFormat:@"%ld ms", (long)buf];
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 0 && row == 4) {
    NSInteger secDur = [audio[@"record_duration_sec"] isKindOfClass:[NSNumber class]]
                           ? [audio[@"record_duration_sec"] integerValue]
                           : 300;
    cell.detailTextLabel.text = [self displayNameForRecDuration:secDur];
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 0 && row == 6) {
    NSString *preset = [fx[@"eq_preset"] isKindOfClass:[NSString class]] ? fx[@"eq_preset"] : @"flat";
    cell.detailTextLabel.text = [self displayNameForEqPreset:preset];
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 0 && row == 8) {
    NSString *drc = [fx[@"drc_mode"] isKindOfClass:[NSString class]] ? fx[@"drc_mode"] : @"off";
    cell.detailTextLabel.text = [self displayNameForDrcMode:drc];
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 0 && row == 10) {
    NSDictionary *curSt = [self.fullState[@"current_station"] isKindOfClass:[NSDictionary class]]
                              ? self.fullState[@"current_station"]
                              : nil;
    NSString *sid = curSt[@"id"];
    NSDictionary *sg = [fx[@"station_gain_db"] isKindOfClass:[NSDictionary class]] ? fx[@"station_gain_db"] : @{};
    double gdb = (sid && [sg[sid] isKindOfClass:[NSNumber class]]) ? [sg[sid] doubleValue] : 0.0;
    cell.detailTextLabel.text = sid ? [NSString stringWithFormat:@"%+.1f dB", gdb] : @"No station";
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 1 && row == 3) {
    double th = [uniq[@"novelty_threshold"] isKindOfClass:[NSNumber class]]
                    ? [uniq[@"novelty_threshold"] doubleValue]
                    : 0.68;
    cell.detailTextLabel.text = [NSString stringWithFormat:@"%d%%", (int)lround(th * 100.0)];
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 2) {
    if (row == 0) {
      NSString *prov = llm[@"provider"] ?: @"openai_compatible";
      cell.detailTextLabel.text =
          [prov isEqualToString:@"anthropic"] ? @"Anthropic" : @"OpenAI-Compatible";
    } else if (row == 1) {
      cell.detailTextLabel.text = llm[@"base_url"] ?: @"";
    } else if (row == 2) {
      NSString *key = llm[@"api_key"] ?: @"";
      cell.detailTextLabel.text =
          key.length > 0 ? [NSString stringWithFormat:@"•••••• (%lu)", (unsigned long)key.length]
                         : @"Not set";
    } else {
      cell.detailTextLabel.text = llm[@"model"] ?: @"gpt-4o-mini";
    }
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 3) {
    if (row == 0) {
      NSString *prov = aid[@"provider"] ?: @"off";
      NSString *name = @"Off";
      if ([prov isEqualToString:@"audd"]) name = @"AudD";
      else if ([prov isEqualToString:@"acoustid"]) name = @"AcoustID";
      else if ([prov isEqualToString:@"shazam_compatible"]) name = @"Shazam-Compatible";
      cell.detailTextLabel.text = name;
    } else if (row == 1) {
      cell.detailTextLabel.text = aid[@"endpoint_url"] ?: @"";
    } else {
      NSString *key = aid[@"api_key"] ?: @"";
      cell.detailTextLabel.text =
          key.length > 0 ? [NSString stringWithFormat:@"•••••• (%lu)", (unsigned long)key.length]
                         : @"Not set";
    }
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 5) {
    NSDictionary *tr = self.settings[@"translation"] ?: @{};
    if (row == 4) {
      cell.detailTextLabel.text = [tr[@"target_language"] isKindOfClass:[NSString class]]
                                      ? tr[@"target_language"]
                                      : @"en";
    } else if (row == 5) {
      NSInteger ch = [tr[@"chunk_seconds"] isKindOfClass:[NSNumber class]]
                         ? [tr[@"chunk_seconds"] integerValue]
                         : 8;
      cell.detailTextLabel.text = [NSString stringWithFormat:@"%ld sec", (long)ch];
    } else if (row == 6) {
      NSString *u = tr[@"stt_base_url"] ?: @"";
      cell.detailTextLabel.text = u.length > 0 ? u : @"(uses LLM URL)";
    } else if (row == 7) {
      NSString *k = tr[@"stt_api_key"] ?: @"";
      cell.detailTextLabel.text = k.length > 0 ? [NSString stringWithFormat:@"•••••• (%lu)", (unsigned long)k.length] : @"(uses LLM Key)";
    } else {
      cell.detailTextLabel.text = tr[@"stt_model"] ?: @"whisper-1";
    }
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 6) {
    NSArray *alarms = [self.fullState[@"alarms"] isKindOfClass:[NSArray class]] ? self.fullState[@"alarms"] : @[];
    NSArray *scheds = [self.fullState[@"scheduled_recordings"] isKindOfClass:[NSArray class]] ? self.fullState[@"scheduled_recordings"] : @[];
    if (row == 1) {
      cell.detailTextLabel.text = [NSString stringWithFormat:@"%lu configured", (unsigned long)alarms.count];
    } else if (row == 3) {
      cell.detailTextLabel.text = [NSString stringWithFormat:@"%lu configured", (unsigned long)scheds.count];
    }
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  } else if (sec == 7) {
    NSArray *recs = [self.fullState[@"recordings"] isKindOfClass:[NSArray class]] ? self.fullState[@"recordings"] : @[];
    double spd = [self.fullState[@"recording_playback_speed"] isKindOfClass:[NSNumber class]]
                     ? [self.fullState[@"recording_playback_speed"] doubleValue]
                     : 1.0;
    if (row == 0) {
      cell.detailTextLabel.text = [NSString stringWithFormat:@"%.2gx", spd];
    } else {
      cell.detailTextLabel.text = [NSString stringWithFormat:@"%lu saved", (unsigned long)recs.count];
    }
    cell.detailTextLabel.textColor = [UIColor secondaryLabelColor];
  }
}

- (UITableViewCell *)switchCellWithTitle:(NSString *)title
                                  value:(BOOL)value
                                   tag:(NSInteger)tag {
  // Unique reuse identifier per switch row prevents a reused UISwitch from
  // being re-tagged for another setting while its toggle animation/event runs.
  NSString *cellId = [NSString stringWithFormat:@"PRSwitchCell_%ld", (long)tag];
  UITableViewCell *cell = [self.tableView dequeueReusableCellWithIdentifier:cellId];
  if (!cell) {
    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:cellId];
    UISwitch *sw = [[UISwitch alloc] init];
    [sw addTarget:self
           action:@selector(onSwitchChanged:)
 forControlEvents:UIControlEventValueChanged];
    cell.accessoryView = sw;
  }
  [self configureSwitchCell:cell title:title value:value tag:tag];
  return cell;
}

- (UITableViewCell *)valueCellWithTitle:(NSString *)title
                                  value:(NSString *)value
                                isError:(BOOL)isError {
  static NSString *cellId = @"PRValueCell";
  UITableViewCell *cell = [self.tableView dequeueReusableCellWithIdentifier:cellId];
  if (!cell) {
    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleValue1 reuseIdentifier:cellId];
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
  }
  cell.textLabel.text = title;
  cell.detailTextLabel.text = value;
  cell.detailTextLabel.textColor = isError ? [UIColor systemRedColor] : [UIColor secondaryLabelColor];
  cell.detailTextLabel.lineBreakMode = NSLineBreakByTruncatingMiddle;
  return cell;
}

- (UITableViewCell *)actionCellWithTitle:(NSString *)title
                                   color:(UIColor *)color
                                  center:(BOOL)center {
  static NSString *cellId = @"PRActionCell";
  UITableViewCell *cell = [self.tableView dequeueReusableCellWithIdentifier:cellId];
  if (!cell) {
    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:cellId];
  }
  cell.textLabel.text = title;
  cell.textLabel.textColor = color ?: PRAccentColor();
  cell.textLabel.textAlignment = center ? NSTextAlignmentCenter : NSTextAlignmentLeft;
  cell.accessoryType = UITableViewCellAccessoryNone;
  return cell;
}

#pragma mark Section Indices (0..8)

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tableView {
  (void)tableView;
  return 9;
}

- (NSString *)tableView:(UITableView *)tableView titleForHeaderInSection:(NSInteger)section {
  (void)tableView;
  switch (section) {
    case 0: return @"Audio & Pro DSP";
    case 1: return @"Uniqueness";
    case 2: return @"LLM API";
    case 3: return @"Audio ID";
    case 4: return @"Announcer (TTS)";
    case 5: return @"Neural Translation";
    case 6: return @"Alarms & Schedules";
    case 7: return @"Recordings";
    default: return @"Data & About";
  }
}

- (NSString *)tableView:(UITableView *)tableView titleForFooterInSection:(NSInteger)section {
  (void)tableView;
  if (section == 8) {
    NSString *ver = self.fullState[@"app_version"] ?: @"1.0.0";
    return [NSString stringWithFormat:@"Progressive Radio v%@ — AGPL-3.0-only", ver];
  }
  return nil;
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section {
  (void)tableView;
  switch (section) {
    case 0: return 11;  // buffer, reconnect, bg, screen, rec_dur, eq, preset, agc, drc, limiter, gain
    case 1: return 4;   // silence_skip_enabled, data_saver_mode, background_probe, novelty_threshold
    case 2: return 4;   // provider, base_url, api_key, model
    case 3: return 3;   // provider, endpoint_url, api_key
    case 4: return 4;   // enabled, announce_station, announce_track, test_speak
    case 5: return 9;   // enabled, meta, stream, orig, lang, chunk, stt_url, stt_key, stt_model
    case 6: return 4;   // add_alarm, manage_alarms, add_sched_rec, manage_sched_recs
    case 7: return 2;   // replay_speed, saved_recordings
    default: return 5;  // export_backup, import_backup, clear_vault, reset_settings, about
  }
}

- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath {
  (void)tableView;
  NSDictionary *audio = self.settings[@"audio"] ?: @{};
  NSDictionary *uniq = self.settings[@"uniqueness"] ?: @{};
  NSDictionary *llm = self.settings[@"llm"] ?: @{};
  NSDictionary *aid = self.settings[@"audio_id"] ?: @{};
  NSDictionary *tts = self.settings[@"tts"] ?: @{};

  NSInteger row = indexPath.row;
  switch (indexPath.section) {
    case 0: {
      NSDictionary *fx = [audio[@"fx"] isKindOfClass:[NSDictionary class]] ? audio[@"fx"] : @{};
      if (row == 0) {
        NSInteger buf = [audio[@"buffer_ms"] isKindOfClass:[NSNumber class]]
                            ? [audio[@"buffer_ms"] integerValue]
                            : 600;
        return [self valueCellWithTitle:@"Buffer Size" value:[NSString stringWithFormat:@"%ld ms", (long)buf] isError:NO];
      } else if (row == 1) {
        BOOL on = [audio[@"auto_reconnect"] isKindOfClass:[NSNumber class]] && [audio[@"auto_reconnect"] boolValue];
        return [self switchCellWithTitle:@"Auto-Reconnect" value:on tag:100];
      } else if (row == 2) {
        BOOL on = [audio[@"background_playback"] isKindOfClass:[NSNumber class]] && [audio[@"background_playback"] boolValue];
        return [self switchCellWithTitle:@"Background Playback" value:on tag:101];
      } else if (row == 3) {
        BOOL on = [audio[@"keep_screen_on"] isKindOfClass:[NSNumber class]] && [audio[@"keep_screen_on"] boolValue];
        return [self switchCellWithTitle:@"Keep Screen On" value:on tag:102];
      } else if (row == 4) {
        NSInteger secDur = [audio[@"record_duration_sec"] isKindOfClass:[NSNumber class]]
                               ? [audio[@"record_duration_sec"] integerValue]
                               : 300;
        return [self valueCellWithTitle:@"Recording Max Duration"
                                  value:[self displayNameForRecDuration:secDur]
                                isError:NO];
      } else if (row == 5) {
        BOOL on = [fx[@"eq_enabled"] isKindOfClass:[NSNumber class]] && [fx[@"eq_enabled"] boolValue];
        return [self switchCellWithTitle:@"5-Band Equalizer" value:on tag:103];
      } else if (row == 6) {
        NSString *preset = [fx[@"eq_preset"] isKindOfClass:[NSString class]] ? fx[@"eq_preset"] : @"flat";
        return [self valueCellWithTitle:@"EQ Preset"
                                  value:[self displayNameForEqPreset:preset]
                                isError:NO];
      } else if (row == 7) {
        BOOL on = [fx[@"loudness_normalization"] isKindOfClass:[NSNumber class]] &&
                  [fx[@"loudness_normalization"] boolValue];
        return [self switchCellWithTitle:@"Loudness Normalization (AGC)" value:on tag:104];
      } else if (row == 8) {
        NSString *drc = [fx[@"drc_mode"] isKindOfClass:[NSString class]] ? fx[@"drc_mode"] : @"off";
        return [self valueCellWithTitle:@"Dynamic Range (DRC)"
                                  value:[self displayNameForDrcMode:drc]
                                isError:NO];
      } else if (row == 9) {
        BOOL on = ![fx[@"limiter_enabled"] isKindOfClass:[NSNumber class]] ||
                  [fx[@"limiter_enabled"] boolValue];
        return [self switchCellWithTitle:@"Soft-Knee Peak Limiter" value:on tag:105];
      } else {
        NSDictionary *curSt = [self.fullState[@"current_station"] isKindOfClass:[NSDictionary class]]
                                  ? self.fullState[@"current_station"]
                                  : nil;
        NSString *sid = curSt[@"id"];
        NSDictionary *sg = [fx[@"station_gain_db"] isKindOfClass:[NSDictionary class]] ? fx[@"station_gain_db"] : @{};
        double gdb = (sid && [sg[sid] isKindOfClass:[NSNumber class]]) ? [sg[sid] doubleValue] : 0.0;
        return [self valueCellWithTitle:@"Station Gain Trim"
                                  value:sid ? [NSString stringWithFormat:@"%+.1f dB", gdb] : @"No station"
                                isError:NO];
      }
    }
    case 1: {
      if (row == 0) {
        BOOL on = [uniq[@"silence_skip_enabled"] isKindOfClass:[NSNumber class]] && [uniq[@"silence_skip_enabled"] boolValue];
        return [self switchCellWithTitle:@"Silence Auto-Skip" value:on tag:110];
      } else if (row == 1) {
        BOOL on = [uniq[@"data_saver_mode"] isKindOfClass:[NSNumber class]] && [uniq[@"data_saver_mode"] boolValue];
        return [self switchCellWithTitle:@"Data Saver (ICY-only)" value:on tag:111];
      } else if (row == 2) {
        BOOL on = [uniq[@"background_probe_enabled"] isKindOfClass:[NSNumber class]] && [uniq[@"background_probe_enabled"] boolValue];
        return [self switchCellWithTitle:@"Background Prober" value:on tag:112];
      } else {
        double th = [uniq[@"novelty_threshold"] isKindOfClass:[NSNumber class]]
                        ? [uniq[@"novelty_threshold"] doubleValue]
                        : 0.68;
        return [self valueCellWithTitle:@"Novelty Threshold"
                                  value:[NSString stringWithFormat:@"%d%%", (int)lround(th * 100.0)]
                                isError:NO];
      }
    }
    case 2: {
      if (row == 0) {
        NSString *prov = llm[@"provider"] ?: @"openai_compatible";
        return [self valueCellWithTitle:@"Provider"
                                  value:[prov isEqualToString:@"anthropic"] ? @"Anthropic" : @"OpenAI-Compatible"
                                isError:NO];
      } else if (row == 1) {
        return [self valueCellWithTitle:@"Base URL" value:llm[@"base_url"] ?: @"" isError:NO];
      } else if (row == 2) {
        NSString *key = llm[@"api_key"] ?: @"";
        return [self valueCellWithTitle:@"API Key"
                                  value:key.length > 0 ? [NSString stringWithFormat:@"•••••• (%lu)", (unsigned long)key.length] : @"Not set"
                                isError:NO];
      } else {
        return [self valueCellWithTitle:@"Model" value:llm[@"model"] ?: @"gpt-4o-mini" isError:NO];
      }
    }
    case 3: {
      if (row == 0) {
        NSString *prov = aid[@"provider"] ?: @"off";
        NSString *name = @"Off";
        if ([prov isEqualToString:@"audd"]) name = @"AudD";
        else if ([prov isEqualToString:@"acoustid"]) name = @"AcoustID";
        else if ([prov isEqualToString:@"shazam_compatible"]) name = @"Shazam-Compatible";
        return [self valueCellWithTitle:@"Provider" value:name isError:NO];
      } else if (row == 1) {
        return [self valueCellWithTitle:@"Endpoint" value:aid[@"endpoint_url"] ?: @"" isError:NO];
      } else {
        NSString *key = aid[@"api_key"] ?: @"";
        return [self valueCellWithTitle:@"API Key"
                                  value:key.length > 0 ? [NSString stringWithFormat:@"•••••• (%lu)", (unsigned long)key.length] : @"Not set"
                                isError:NO];
      }
    }
    case 4: {
      if (row == 0) {
        BOOL on = [tts[@"enabled"] isKindOfClass:[NSNumber class]] && [tts[@"enabled"] boolValue];
        return [self switchCellWithTitle:@"Enabled" value:on tag:140];
      } else if (row == 1) {
        BOOL on = [tts[@"announce_station"] isKindOfClass:[NSNumber class]] && [tts[@"announce_station"] boolValue];
        return [self switchCellWithTitle:@"Speak Station" value:on tag:141];
      } else if (row == 2) {
        BOOL on = [tts[@"announce_track"] isKindOfClass:[NSNumber class]] && [tts[@"announce_track"] boolValue];
        return [self switchCellWithTitle:@"Speak Track" value:on tag:142];
      } else {
        return [self actionCellWithTitle:@"Test Speak" color:PRAccentColor() center:NO];
      }
    }
    case 5: {
      NSDictionary *tr = self.settings[@"translation"] ?: @{};
      if (row == 0) {
        BOOL on = [tr[@"enabled"] isKindOfClass:[NSNumber class]] && [tr[@"enabled"] boolValue];
        return [self switchCellWithTitle:@"Neural Translation" value:on tag:150];
      } else if (row == 1) {
        BOOL on = ![tr[@"translate_metadata"] isKindOfClass:[NSNumber class]] ||
                  [tr[@"translate_metadata"] boolValue];
        return [self switchCellWithTitle:@"Translate Metadata" value:on tag:151];
      } else if (row == 2) {
        BOOL on = [tr[@"translate_stream"] isKindOfClass:[NSNumber class]] &&
                  [tr[@"translate_stream"] boolValue];
        return [self switchCellWithTitle:@"Translate Stream Speech" value:on tag:152];
      } else if (row == 3) {
        BOOL on = ![tr[@"show_original"] isKindOfClass:[NSNumber class]] ||
                  [tr[@"show_original"] boolValue];
        return [self switchCellWithTitle:@"Show Original Text" value:on tag:153];
      } else if (row == 4) {
        NSString *lang = [tr[@"target_language"] isKindOfClass:[NSString class]] ? tr[@"target_language"] : @"en";
        return [self valueCellWithTitle:@"Target Language" value:lang isError:NO];
      } else if (row == 5) {
        NSInteger ch = [tr[@"chunk_seconds"] isKindOfClass:[NSNumber class]] ? [tr[@"chunk_seconds"] integerValue] : 8;
        return [self valueCellWithTitle:@"Stream Audio Chunk" value:[NSString stringWithFormat:@"%ld sec", (long)ch] isError:NO];
      } else if (row == 6) {
        NSString *u = tr[@"stt_base_url"] ?: @"";
        return [self valueCellWithTitle:@"STT Base URL" value:u.length > 0 ? u : @"(uses LLM URL)" isError:NO];
      } else if (row == 7) {
        NSString *k = tr[@"stt_api_key"] ?: @"";
        return [self valueCellWithTitle:@"STT API Key"
                                  value:k.length > 0 ? [NSString stringWithFormat:@"•••••• (%lu)", (unsigned long)k.length] : @"(uses LLM Key)"
                                isError:NO];
      } else {
        return [self valueCellWithTitle:@"STT Model" value:tr[@"stt_model"] ?: @"whisper-1" isError:NO];
      }
    }
    case 6: {
      NSArray *alarms = [self.fullState[@"alarms"] isKindOfClass:[NSArray class]] ? self.fullState[@"alarms"] : @[];
      NSArray *scheds = [self.fullState[@"scheduled_recordings"] isKindOfClass:[NSArray class]] ? self.fullState[@"scheduled_recordings"] : @[];
      if (row == 0) {
        return [self actionCellWithTitle:@"+ Add Radio Alarm" color:PRAccentColor() center:NO];
      } else if (row == 1) {
        return [self valueCellWithTitle:@"Manage Alarms"
                                  value:[NSString stringWithFormat:@"%lu configured", (unsigned long)alarms.count]
                                isError:NO];
      } else if (row == 2) {
        return [self actionCellWithTitle:@"+ Schedule Recording" color:PRAccentColor() center:NO];
      } else {
        return [self valueCellWithTitle:@"Manage Scheduled Recordings"
                                  value:[NSString stringWithFormat:@"%lu configured", (unsigned long)scheds.count]
                                isError:NO];
      }
    }
    case 7: {
      NSArray *recs = [self.fullState[@"recordings"] isKindOfClass:[NSArray class]] ? self.fullState[@"recordings"] : @[];
      double spd = [self.fullState[@"recording_playback_speed"] isKindOfClass:[NSNumber class]]
                       ? [self.fullState[@"recording_playback_speed"] doubleValue]
                       : 1.0;
      if (row == 0) {
        return [self valueCellWithTitle:@"Replay Speed"
                                  value:[NSString stringWithFormat:@"%.2gx", spd]
                                isError:NO];
      } else {
        return [self valueCellWithTitle:@"Saved Recordings"
                                  value:[NSString stringWithFormat:@"%lu saved", (unsigned long)recs.count]
                                isError:NO];
      }
    }
    default: {
      if (row == 0) {
        return [self actionCellWithTitle:@"Export Full Backup (.json)" color:PRAccentColor() center:NO];
      } else if (row == 1) {
        return [self actionCellWithTitle:@"Import Full Backup (Clipboard JSON)" color:PRAccentColor() center:NO];
      } else if (row == 2) {
        return [self actionCellWithTitle:@"Clear Fingerprint Vault" color:[UIColor systemRedColor] center:NO];
      } else if (row == 3) {
        return [self actionCellWithTitle:@"Reset All Settings" color:[UIColor systemRedColor] center:NO];
      } else {
        NSString *ver = self.fullState[@"app_version"] ?: @"1.0.0";
        return [self actionCellWithTitle:[NSString stringWithFormat:@"Progressive Radio v%@ — AGPL-3.0-only", ver]
                                   color:[UIColor secondaryLabelColor]
                                  center:YES];
      }
    }
  }
}

- (void)onSwitchChanged:(UISwitch *)sender {
  NSInteger tag = sender.tag;
  BOOL on = sender.isOn;
  switch (tag) {
    case 100:
      [self updateSubSection:@"audio"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"auto_reconnect"] = @(on);
                       }];
      break;
    case 101:
      [self updateSubSection:@"audio"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"background_playback"] = @(on);
                       }];
      break;
    case 102:
      [self updateSubSection:@"audio"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"keep_screen_on"] = @(on);
                       }];
      break;
    case 103:
      [self updateAudioFx:^(NSMutableDictionary *fx) {
        fx[@"eq_enabled"] = @(on);
      }];
      break;
    case 104:
      [self updateAudioFx:^(NSMutableDictionary *fx) {
        fx[@"loudness_normalization"] = @(on);
      }];
      break;
    case 105:
      [self updateAudioFx:^(NSMutableDictionary *fx) {
        fx[@"limiter_enabled"] = @(on);
      }];
      break;
    case 110:
      [self updateSubSection:@"uniqueness"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"silence_skip_enabled"] = @(on);
                       }];
      break;
    case 111:
      [self updateSubSection:@"uniqueness"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"data_saver_mode"] = @(on);
                       }];
      break;
    case 112:
      [self updateSubSection:@"uniqueness"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"background_probe_enabled"] = @(on);
                       }];
      break;
    case 140:
      [self updateSubSection:@"tts"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"enabled"] = @(on);
                       }];
      break;
    case 141:
      [self updateSubSection:@"tts"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"announce_station"] = @(on);
                       }];
      break;
    case 142:
      [self updateSubSection:@"tts"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"announce_track"] = @(on);
                       }];
      break;
    case 150:
      [self updateSubSection:@"translation"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"enabled"] = @(on);
                       }];
      break;
    case 151:
      [self updateSubSection:@"translation"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"translate_metadata"] = @(on);
                       }];
      break;
    case 152:
      [self updateSubSection:@"translation"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"translate_stream"] = @(on);
                       }];
      break;
    case 153:
      [self updateSubSection:@"translation"
                       block:^(NSMutableDictionary *sub) {
                         sub[@"show_original"] = @(on);
                       }];
      break;
    default:
      break;
  }
}

- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  NSDictionary *audio = self.settings[@"audio"] ?: @{};
  NSDictionary *uniq = self.settings[@"uniqueness"] ?: @{};
  NSDictionary *llm = self.settings[@"llm"] ?: @{};
  NSDictionary *aid = self.settings[@"audio_id"] ?: @{};

  NSInteger sec = indexPath.section;
  NSInteger row = indexPath.row;

  if (sec == 0 && row == 0) {
    NSArray<NSNumber *> *vals = @[ @300, @450, @600, @800, @1200 ];
    NSArray<NSString *> *labels = @[ @"300 ms", @"450 ms", @"600 ms (default)", @"800 ms", @"1200 ms" ];
    NSInteger cur = [audio[@"buffer_ms"] isKindOfClass:[NSNumber class]] ? [audio[@"buffer_ms"] integerValue] : 600;
    NSInteger idx = (NSInteger)[vals indexOfObject:@(cur)];
    if (idx == NSNotFound) idx = 2;
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"Buffer Size"
                      options:labels
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         NSNumber *value = vals[(NSUInteger)picked];
                         [weakSelf updateSubSection:@"audio"
                                              block:^(NSMutableDictionary *sub) {
                                                sub[@"buffer_ms"] = value;
                                              }];
                       }];
  } else if (sec == 0 && row == 4) {
    NSArray<NSNumber *> *vals = @[ @0, @30, @60, @180, @300, @600, @900, @1800, @3600 ];
    NSArray<NSString *> *labels = @[
      @"Unlimited", @"30 sec", @"1 min", @"3 min", @"5 min (default)",
      @"10 min", @"15 min", @"30 min", @"60 min"
    ];
    NSInteger cur = [audio[@"record_duration_sec"] isKindOfClass:[NSNumber class]]
                        ? [audio[@"record_duration_sec"] integerValue]
                        : 300;
    NSInteger idx = (NSInteger)[vals indexOfObject:@(cur)];
    if (idx == NSNotFound) idx = 4;
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"Recording Max Duration"
                      options:labels
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         NSNumber *value = vals[(NSUInteger)picked];
                         [weakSelf updateSubSection:@"audio"
                                              block:^(NSMutableDictionary *sub) {
                                                sub[@"record_duration_sec"] = value;
                                              }];
                       }];
  } else if (sec == 0 && row == 6) {
    NSDictionary *fx = [audio[@"fx"] isKindOfClass:[NSDictionary class]] ? audio[@"fx"] : @{};
    NSArray<NSString *> *keys = @[
      @"flat", @"bass_boost", @"vocal_radio", @"rock",
      @"jazz", @"classical", @"electronic", @"late_night"
    ];
    NSArray<NSString *> *labels = @[
      @"Flat", @"Bass Boost", @"Vocal / Radio", @"Rock",
      @"Jazz", @"Classical", @"Electronic", @"Late Night"
    ];
    NSArray<NSArray<NSNumber *> *> *curves = @[
      @[ @0.0, @0.0, @0.0, @0.0, @0.0 ],
      @[ @5.5, @3.0, @0.0, @(-0.5), @1.0 ],
      @[ @(-2.5), @1.5, @4.0, @3.0, @(-1.0) ],
      @[ @4.0, @1.5, @(-1.0), @2.5, @3.5 ],
      @[ @2.5, @1.0, @1.5, @2.0, @1.5 ],
      @[ @2.0, @0.0, @0.0, @1.5, @3.0 ],
      @[ @5.0, @2.0, @(-1.5), @2.5, @4.5 ],
      @[ @(-3.5), @1.0, @2.5, @1.5, @(-3.0) ]
    ];
    NSString *cur = [fx[@"eq_preset"] isKindOfClass:[NSString class]] ? fx[@"eq_preset"] : @"flat";
    NSInteger idx = (NSInteger)[keys indexOfObject:cur];
    if (idx == NSNotFound) idx = 0;
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"EQ Preset"
                      options:labels
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         NSString *key = keys[(NSUInteger)picked];
                         NSArray<NSNumber *> *bands = curves[(NSUInteger)picked];
                         [weakSelf updateAudioFx:^(NSMutableDictionary *mfx) {
                           mfx[@"eq_preset"] = key;
                           mfx[@"eq_bands_db"] = bands;
                           mfx[@"eq_enabled"] = @(![key isEqualToString:@"flat"]);
                         }];
                       }];
  } else if (sec == 0 && row == 8) {
    NSDictionary *fx = [audio[@"fx"] isKindOfClass:[NSDictionary class]] ? audio[@"fx"] : @{};
    NSArray<NSString *> *keys = @[ @"off", @"gentle", @"night_strong" ];
    NSArray<NSString *> *labels = @[ @"Off", @"Gentle", @"Night Mode" ];
    NSString *cur = [fx[@"drc_mode"] isKindOfClass:[NSString class]] ? fx[@"drc_mode"] : @"off";
    NSInteger idx = (NSInteger)[keys indexOfObject:cur];
    if (idx == NSNotFound) idx = 0;
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"Dynamic Range (DRC)"
                      options:labels
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         NSString *key = keys[(NSUInteger)picked];
                         [weakSelf updateAudioFx:^(NSMutableDictionary *mfx) {
                           mfx[@"drc_mode"] = key;
                         }];
                       }];
  } else if (sec == 0 && row == 10) {
    NSDictionary *curSt = [self.fullState[@"current_station"] isKindOfClass:[NSDictionary class]]
                              ? self.fullState[@"current_station"]
                              : nil;
    NSString *sid = curSt[@"id"];
    if (sid.length == 0) return;
    NSDictionary *fx = [audio[@"fx"] isKindOfClass:[NSDictionary class]] ? audio[@"fx"] : @{};
    NSDictionary *sg = [fx[@"station_gain_db"] isKindOfClass:[NSDictionary class]] ? fx[@"station_gain_db"] : @{};
    double curGain = [sg[sid] isKindOfClass:[NSNumber class]] ? [sg[sid] doubleValue] : 0.0;
    NSArray<NSNumber *> *vals = @[ @(-9.0), @(-6.0), @(-3.0), @(0.0), @(3.0), @(6.0), @(9.0) ];
    NSArray<NSString *> *labels = @[ @"-9 dB", @"-6 dB", @"-3 dB", @"0 dB (default)", @"+3 dB", @"+6 dB", @"+9 dB" ];
    NSInteger idx = 3;
    for (NSUInteger i = 0; i < vals.count; i++) {
      if (fabs(curGain - vals[i].doubleValue) < 1.5) {
        idx = (NSInteger)i;
        break;
      }
    }
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"Station Gain Trim"
                      options:labels
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         double val = vals[(NSUInteger)picked].doubleValue;
                         [weakSelf updateAudioFx:^(NSMutableDictionary *mfx) {
                           NSMutableDictionary *msg =
                               [mfx[@"station_gain_db"] isKindOfClass:[NSDictionary class]]
                                   ? [mfx[@"station_gain_db"] mutableCopy]
                                   : [NSMutableDictionary dictionary];
                           if (fabs(val) < 0.05) {
                             [msg removeObjectForKey:sid];
                           } else {
                             msg[sid] = @(val);
                           }
                           mfx[@"station_gain_db"] = msg;
                         }];
                       }];
  } else if (sec == 1 && row == 3) {
    NSArray<NSNumber *> *vals = @[ @0.55, @0.68, @0.78, @0.85 ];
    NSArray<NSString *> *labels = @[ @"55%", @"68% (default)", @"78%", @"85%" ];
    double th = [uniq[@"novelty_threshold"] isKindOfClass:[NSNumber class]] ? [uniq[@"novelty_threshold"] doubleValue] : 0.68;
    NSInteger idx = 1;
    for (NSUInteger i = 0; i < vals.count; i++) {
      if (fabs(th - vals[i].doubleValue) < 0.02) {
        idx = (NSInteger)i;
        break;
      }
    }
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"Novelty Threshold"
                      options:labels
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         NSNumber *value = vals[(NSUInteger)picked];
                         [weakSelf updateSubSection:@"uniqueness"
                                              block:^(NSMutableDictionary *sub) {
                                                sub[@"novelty_threshold"] = value;
                                              }];
                       }];
  } else if (sec == 2 && row == 0) {
    NSString *cur = llm[@"provider"] ?: @"openai_compatible";
    NSInteger idx = [cur isEqualToString:@"anthropic"] ? 1 : 0;
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"LLM Provider"
                      options:@[ @"OpenAI-Compatible", @"Anthropic" ]
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         NSString *prov = (picked == 1) ? @"anthropic" : @"openai_compatible";
                         [weakSelf updateSubSection:@"llm"
                                              block:^(NSMutableDictionary *sub) {
                                                sub[@"provider"] = prov;
                                              }];
                       }];
  } else if (sec == 2 && row == 1) {
    __weak typeof(self) weakSelf = self;
    [self showTextEditAlertTitle:@"LLM Base URL"
                         current:llm[@"base_url"] ?: @""
                          secure:NO
                          onSave:^(NSString *val) {
                            [weakSelf updateSubSection:@"llm"
                                                 block:^(NSMutableDictionary *sub) {
                                                   sub[@"base_url"] = val;
                                                 }];
                          }];
  } else if (sec == 2 && row == 2) {
    __weak typeof(self) weakSelf = self;
    [self showTextEditAlertTitle:@"LLM API Key"
                         current:llm[@"api_key"] ?: @""
                          secure:YES
                          onSave:^(NSString *val) {
                            [weakSelf updateSubSection:@"llm"
                                                 block:^(NSMutableDictionary *sub) {
                                                   sub[@"api_key"] = val;
                                                 }];
                          }];
  } else if (sec == 2 && row == 3) {
    __weak typeof(self) weakSelf = self;
    [self showTextEditAlertTitle:@"LLM Model"
                         current:llm[@"model"] ?: @"gpt-4o-mini"
                          secure:NO
                          onSave:^(NSString *val) {
                            [weakSelf updateSubSection:@"llm"
                                                 block:^(NSMutableDictionary *sub) {
                                                   sub[@"model"] = val;
                                                 }];
                          }];
  } else if (sec == 3 && row == 0) {
    NSString *cur = aid[@"provider"] ?: @"off";
    NSInteger idx = 0;
    if ([cur isEqualToString:@"audd"]) idx = 1;
    else if ([cur isEqualToString:@"acoustid"]) idx = 2;
    else if ([cur isEqualToString:@"shazam_compatible"]) idx = 3;
    __weak typeof(self) weakSelf = self;
    [self showPickerWithTitle:@"Audio ID Provider"
                      options:@[ @"Off", @"AudD", @"AcoustID", @"Shazam-Compatible" ]
                 currentIndex:idx
                       onPick:^(NSInteger picked) {
                         NSArray<NSString *> *keys = @[ @"off", @"audd", @"acoustid", @"shazam_compatible" ];
                         NSArray<NSString *> *urls = @[
                           @"https://api.audd.io/",
                           @"https://api.audd.io/",
                           @"https://api.acoustid.org/v2/lookup",
                           @"https://api.shazam.example/identify"
                         ];
                         [weakSelf updateSubSection:@"audio_id"
                                              block:^(NSMutableDictionary *sub) {
                                                sub[@"provider"] = keys[(NSUInteger)picked];
                                                sub[@"endpoint_url"] = urls[(NSUInteger)picked];
                                              }];
                       }];
  } else if (sec == 3 && row == 1) {
    __weak typeof(self) weakSelf = self;
    [self showTextEditAlertTitle:@"Audio ID Endpoint"
                         current:aid[@"endpoint_url"] ?: @""
                          secure:NO
                          onSave:^(NSString *val) {
                            [weakSelf updateSubSection:@"audio_id"
                                                 block:^(NSMutableDictionary *sub) {
                                                   sub[@"endpoint_url"] = val;
                                                 }];
                          }];
  } else if (sec == 3 && row == 2) {
    __weak typeof(self) weakSelf = self;
    [self showTextEditAlertTitle:@"Audio ID API Key"
                         current:aid[@"api_key"] ?: @""
                          secure:YES
                          onSave:^(NSString *val) {
                            [weakSelf updateSubSection:@"audio_id"
                                                 block:^(NSMutableDictionary *sub) {
                                                   sub[@"api_key"] = val;
                                                 }];
                          }];
  } else if (sec == 4 && row == 3) {
    pradio_ios_announce_now();
  } else if (sec == 5) {
    NSDictionary *tr = self.settings[@"translation"] ?: @{};
    __weak typeof(self) weakSelf = self;
    if (row == 4) {
      NSArray<NSString *> *codes = @[ @"en", @"ru", @"uk", @"de", @"fr", @"es", @"it", @"pt", @"pl", @"tr", @"zh", @"ja" ];
      NSArray<NSString *> *labels = @[ @"English", @"Russian", @"Ukrainian", @"German", @"French", @"Spanish",
                                       @"Italian", @"Portuguese", @"Polish", @"Turkish", @"Chinese", @"Japanese" ];
      NSString *cur = tr[@"target_language"] ?: @"en";
      NSInteger idx = (NSInteger)[codes indexOfObject:cur];
      if (idx == NSNotFound) idx = 0;
      [self showPickerWithTitle:@"Target Language"
                        options:labels
                   currentIndex:idx
                         onPick:^(NSInteger picked) {
                           NSString *code = codes[(NSUInteger)picked];
                           [weakSelf updateSubSection:@"translation"
                                                block:^(NSMutableDictionary *sub) {
                                                  sub[@"target_language"] = code;
                                                }];
                         }];
    } else if (row == 5) {
      NSArray<NSNumber *> *vals = @[ @4, @6, @8, @10 ];
      NSArray<NSString *> *labels = @[ @"4 sec", @"6 sec", @"8 sec (default)", @"10 sec" ];
      NSInteger cur = [tr[@"chunk_seconds"] isKindOfClass:[NSNumber class]] ? [tr[@"chunk_seconds"] integerValue] : 8;
      NSInteger idx = (NSInteger)[vals indexOfObject:@(cur)];
      if (idx == NSNotFound) idx = 2;
      [self showPickerWithTitle:@"Stream Audio Chunk"
                        options:labels
                   currentIndex:idx
                         onPick:^(NSInteger picked) {
                           NSNumber *v = vals[(NSUInteger)picked];
                           [weakSelf updateSubSection:@"translation"
                                                block:^(NSMutableDictionary *sub) {
                                                  sub[@"chunk_seconds"] = v;
                                                }];
                         }];
    } else if (row == 6) {
      [self showTextEditAlertTitle:@"STT Base URL"
                           current:tr[@"stt_base_url"] ?: @""
                            secure:NO
                            onSave:^(NSString *val) {
                              [weakSelf updateSubSection:@"translation"
                                                   block:^(NSMutableDictionary *sub) {
                                                     sub[@"stt_base_url"] = val;
                                                   }];
                            }];
    } else if (row == 7) {
      [self showTextEditAlertTitle:@"STT API Key"
                           current:tr[@"stt_api_key"] ?: @""
                            secure:YES
                            onSave:^(NSString *val) {
                              [weakSelf updateSubSection:@"translation"
                                                   block:^(NSMutableDictionary *sub) {
                                                     sub[@"stt_api_key"] = val;
                                                   }];
                            }];
    } else if (row == 8) {
      [self showTextEditAlertTitle:@"STT Model"
                           current:tr[@"stt_model"] ?: @"whisper-1"
                            secure:NO
                            onSave:^(NSString *val) {
                              [weakSelf updateSubSection:@"translation"
                                                   block:^(NSMutableDictionary *sub) {
                                                     sub[@"stt_model"] = val;
                                                   }];
                            }];
    }
  } else if (sec == 6) {
    NSDictionary *curSt = [self.fullState[@"current_station"] isKindOfClass:[NSDictionary class]]
                              ? self.fullState[@"current_station"]
                              : nil;
    NSString *curSid = curSt[@"id"] ?: @"";
    NSString *curName = curSt[@"name"] ?: @"Radio Alarm";
    if (row == 0) {
      UIAlertController *alert =
          [UIAlertController alertControllerWithTitle:@"Add Radio Alarm"
                                              message:@"Enter time in 24h HH:MM format (daily)"
                                       preferredStyle:UIAlertControllerStyleAlert];
      [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
        tf.text = @"07:30";
        tf.placeholder = @"HH:MM";
        tf.keyboardType = UIKeyboardTypeNumbersAndPunctuation;
      }];
      [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
        tf.text = curName;
        tf.placeholder = @"Alarm label";
      }];
      [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
      [alert addAction:[UIAlertAction actionWithTitle:@"Add Daily"
                                                style:UIAlertActionStyleDefault
                                              handler:^(UIAlertAction *a) {
                                                (void)a;
                                                NSArray<NSString *> *parts =
                                                    [(alert.textFields[0].text ?: @"07:30") componentsSeparatedByString:@":"];
                                                int h = parts.count > 0 ? [parts[0] intValue] : 7;
                                                int m = parts.count > 1 ? [parts[1] intValue] : 30;
                                                NSString *lbl = alert.textFields[1].text ?: curName;
                                                pradio_ios_add_alarm(lbl.UTF8String, curSid.UTF8String,
                                                                     h, m, 0x7Fu, 20, 5);
                                              }]];
      [alert addAction:[UIAlertAction actionWithTitle:@"Add Once"
                                                style:UIAlertActionStyleDefault
                                              handler:^(UIAlertAction *a) {
                                                (void)a;
                                                NSArray<NSString *> *parts =
                                                    [(alert.textFields[0].text ?: @"07:30") componentsSeparatedByString:@":"];
                                                int h = parts.count > 0 ? [parts[0] intValue] : 7;
                                                int m = parts.count > 1 ? [parts[1] intValue] : 30;
                                                NSString *lbl = alert.textFields[1].text ?: curName;
                                                pradio_ios_add_alarm(lbl.UTF8String, curSid.UTF8String,
                                                                     h, m, 0u, 20, 5);
                                              }]];
      [self presentViewController:alert animated:YES completion:nil];
    } else if (row == 1) {
      NSArray *alarms = [self.fullState[@"alarms"] isKindOfClass:[NSArray class]] ? self.fullState[@"alarms"] : @[];
      UIAlertController *sheet =
          [UIAlertController alertControllerWithTitle:@"Configured Alarms"
                                              message:alarms.count == 0 ? @"No alarms yet." : @"Select an alarm to toggle or delete"
                                       preferredStyle:UIAlertControllerStyleActionSheet];
      __weak typeof(self) weakSelf = self;
      for (NSDictionary *al in alarms) {
        NSString *alarmId = al[@"id"] ?: @"";
        NSString *lbl = al[@"label"] ?: @"Alarm";
        int h = [al[@"hour"] intValue];
        int m = [al[@"minute"] intValue];
        BOOL on = [al[@"enabled"] boolValue];
        NSString *title = [NSString stringWithFormat:@"%02d:%02d — %@ (%@)", h, m, lbl, on ? @"On" : @"Off"];
        [sheet addAction:[UIAlertAction actionWithTitle:title
                                                  style:UIAlertActionStyleDefault
                                                handler:^(UIAlertAction *a) {
                                                  (void)a;
                                                  UIAlertController *act =
                                                      [UIAlertController alertControllerWithTitle:title
                                                                                          message:nil
                                                                                   preferredStyle:UIAlertControllerStyleActionSheet];
                                                  [act addAction:[UIAlertAction actionWithTitle:(on ? @"Disable" : @"Enable")
                                                                                          style:UIAlertActionStyleDefault
                                                                                        handler:^(UIAlertAction *x) {
                                                                                          (void)x;
                                                                                          pradio_ios_toggle_alarm(alarmId.UTF8String, on ? 0 : 1);
                                                                                        }]];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Delete Alarm"
                                                                                          style:UIAlertActionStyleDestructive
                                                                                        handler:^(UIAlertAction *x) {
                                                                                          (void)x;
                                                                                          pradio_ios_delete_alarm(alarmId.UTF8String);
                                                                                        }]];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Cancel"
                                                                                          style:UIAlertActionStyleCancel
                                                                                        handler:nil]];
                                                  if (act.popoverPresentationController) {
                                                    act.popoverPresentationController.sourceView = weakSelf.view;
                                                    act.popoverPresentationController.sourceRect =
                                                        CGRectMake(CGRectGetMidX(weakSelf.view.bounds), CGRectGetMidY(weakSelf.view.bounds), 1, 1);
                                                  }
                                                  [weakSelf presentViewController:act animated:YES completion:nil];
                                                }]];
      }
      [sheet addAction:[UIAlertAction actionWithTitle:@"Close" style:UIAlertActionStyleCancel handler:nil]];
      if (sheet.popoverPresentationController) {
        sheet.popoverPresentationController.sourceView = self.view;
        sheet.popoverPresentationController.sourceRect =
            CGRectMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds), 1, 1);
      }
      [self presentViewController:sheet animated:YES completion:nil];
    } else if (row == 2) {
      UIAlertController *alert =
          [UIAlertController alertControllerWithTitle:@"Schedule Recording"
                                              message:@"Enter start time HH:MM and duration in minutes"
                                       preferredStyle:UIAlertControllerStyleAlert];
      [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
        tf.text = @"20:00";
        tf.placeholder = @"HH:MM";
        tf.keyboardType = UIKeyboardTypeNumbersAndPunctuation;
      }];
      [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
        tf.text = @"30";
        tf.placeholder = @"Duration (minutes)";
        tf.keyboardType = UIKeyboardTypeNumberPad;
      }];
      [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
      [alert addAction:[UIAlertAction actionWithTitle:@"Schedule"
                                                style:UIAlertActionStyleDefault
                                              handler:^(UIAlertAction *a) {
                                                (void)a;
                                                NSArray<NSString *> *parts =
                                                    [(alert.textFields[0].text ?: @"20:00") componentsSeparatedByString:@":"];
                                                int h = parts.count > 0 ? [parts[0] intValue] : 20;
                                                int m = parts.count > 1 ? [parts[1] intValue] : 0;
                                                int mins = MAX(1, [alert.textFields[1].text intValue]);
                                                pradio_ios_add_scheduled_recording(
                                                    curName.UTF8String, curSid.UTF8String, h, m, mins * 60, 0u);
                                              }]];
      [self presentViewController:alert animated:YES completion:nil];
    } else if (row == 3) {
      NSArray *scheds = [self.fullState[@"scheduled_recordings"] isKindOfClass:[NSArray class]]
                            ? self.fullState[@"scheduled_recordings"]
                            : @[];
      UIAlertController *sheet =
          [UIAlertController alertControllerWithTitle:@"Scheduled Recordings"
                                              message:scheds.count == 0 ? @"No schedules yet." : @"Tap to toggle or delete"
                                       preferredStyle:UIAlertControllerStyleActionSheet];
      __weak typeof(self) weakSelf = self;
      for (NSDictionary *sr in scheds) {
        NSString *rid = sr[@"id"] ?: @"";
        NSString *lbl = sr[@"label"] ?: @"Scheduled Rec";
        int h = [sr[@"hour"] intValue];
        int m = [sr[@"minute"] intValue];
        int dur = [sr[@"duration_sec"] intValue];
        BOOL on = [sr[@"enabled"] boolValue];
        NSString *title = [NSString stringWithFormat:@"%02d:%02d (%dm) — %@ [%@]",
                                                     h, m, MAX(1, dur / 60), lbl, on ? @"On" : @"Off"];
        [sheet addAction:[UIAlertAction actionWithTitle:title
                                                  style:UIAlertActionStyleDefault
                                                handler:^(UIAlertAction *a) {
                                                  (void)a;
                                                  UIAlertController *act =
                                                      [UIAlertController alertControllerWithTitle:title
                                                                                          message:nil
                                                                                   preferredStyle:UIAlertControllerStyleActionSheet];
                                                  [act addAction:[UIAlertAction actionWithTitle:(on ? @"Disable" : @"Enable")
                                                                                          style:UIAlertActionStyleDefault
                                                                                        handler:^(UIAlertAction *x) {
                                                                                          (void)x;
                                                                                          pradio_ios_toggle_scheduled_recording(rid.UTF8String, on ? 0 : 1);
                                                                                        }]];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Delete Schedule"
                                                                                          style:UIAlertActionStyleDestructive
                                                                                        handler:^(UIAlertAction *x) {
                                                                                          (void)x;
                                                                                          pradio_ios_delete_scheduled_recording(rid.UTF8String);
                                                                                        }]];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Cancel"
                                                                                          style:UIAlertActionStyleCancel
                                                                                        handler:nil]];
                                                  if (act.popoverPresentationController) {
                                                    act.popoverPresentationController.sourceView = weakSelf.view;
                                                    act.popoverPresentationController.sourceRect =
                                                        CGRectMake(CGRectGetMidX(weakSelf.view.bounds), CGRectGetMidY(weakSelf.view.bounds), 1, 1);
                                                  }
                                                  [weakSelf presentViewController:act animated:YES completion:nil];
                                                }]];
      }
      [sheet addAction:[UIAlertAction actionWithTitle:@"Close" style:UIAlertActionStyleCancel handler:nil]];
      if (sheet.popoverPresentationController) {
        sheet.popoverPresentationController.sourceView = self.view;
        sheet.popoverPresentationController.sourceRect =
            CGRectMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds), 1, 1);
      }
      [self presentViewController:sheet animated:YES completion:nil];
    }
  } else if (sec == 7) {
    if (row == 0) {
      NSArray<NSNumber *> *vals = @[ @0.5, @0.75, @1.0, @1.25, @1.5, @2.0 ];
      NSArray<NSString *> *labels = @[ @"0.5x", @"0.75x", @"1.0x (normal)", @"1.25x", @"1.5x", @"2.0x" ];
      double cur = [self.fullState[@"recording_playback_speed"] isKindOfClass:[NSNumber class]]
                       ? [self.fullState[@"recording_playback_speed"] doubleValue]
                       : 1.0;
      NSInteger idx = 2;
      for (NSUInteger i = 0; i < vals.count; i++) {
        if (fabs(cur - vals[i].doubleValue) < 0.05) {
          idx = (NSInteger)i;
          break;
        }
      }
      [self showPickerWithTitle:@"Recording Replay Speed"
                        options:labels
                   currentIndex:idx
                         onPick:^(NSInteger picked) {
                           pradio_ios_set_playback_speed(vals[(NSUInteger)picked].doubleValue);
                         }];
    } else if (row == 1) {
      pradio_ios_refresh_recordings();
      NSArray *recs = [self.fullState[@"recordings"] isKindOfClass:[NSArray class]] ? self.fullState[@"recordings"] : @[];
      double spd = [self.fullState[@"recording_playback_speed"] isKindOfClass:[NSNumber class]]
                       ? [self.fullState[@"recording_playback_speed"] doubleValue]
                       : 1.0;
      UIAlertController *sheet =
          [UIAlertController alertControllerWithTitle:@"Saved Recordings"
                                              message:recs.count == 0 ? @"No WAV recordings saved yet." : @"Select a recording to play, share, or delete"
                                       preferredStyle:UIAlertControllerStyleActionSheet];
      __weak typeof(self) weakSelf = self;
      for (NSDictionary *rec in recs) {
        NSString *fname = rec[@"filename"] ?: @"recording.wav";
        NSString *path = rec[@"path"] ?: @"";
        NSInteger dur = [rec[@"duration_sec"] integerValue];
        NSString *title = [NSString stringWithFormat:@"%@ (%02ld:%02ld)",
                                                     fname, (long)(dur / 60), (long)(dur % 60)];
        [sheet addAction:[UIAlertAction actionWithTitle:title
                                                  style:UIAlertActionStyleDefault
                                                handler:^(UIAlertAction *a) {
                                                  (void)a;
                                                  UIAlertController *act =
                                                      [UIAlertController alertControllerWithTitle:title
                                                                                          message:nil
                                                                                   preferredStyle:UIAlertControllerStyleActionSheet];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Play Recording"
                                                                                          style:UIAlertActionStyleDefault
                                                                                        handler:^(UIAlertAction *x) {
                                                                                          (void)x;
                                                                                          pradio_ios_play_recording(path.UTF8String, spd);
                                                                                        }]];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Share WAV File"
                                                                                          style:UIAlertActionStyleDefault
                                                                                        handler:^(UIAlertAction *x) {
                                                                                          (void)x;
                                                                                          NSURL *url = [NSURL fileURLWithPath:path];
                                                                                          UIActivityViewController *sv =
                                                                                              [[UIActivityViewController alloc] initWithActivityItems:@[ url ]
                                                                                                                                applicationActivities:nil];
                                                                                          if (sv.popoverPresentationController) {
                                                                                            sv.popoverPresentationController.sourceView = weakSelf.view;
                                                                                            sv.popoverPresentationController.sourceRect =
                                                                                                CGRectMake(CGRectGetMidX(weakSelf.view.bounds), CGRectGetMidY(weakSelf.view.bounds), 1, 1);
                                                                                          }
                                                                                          [weakSelf presentViewController:sv animated:YES completion:nil];
                                                                                        }]];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Delete Recording"
                                                                                          style:UIAlertActionStyleDestructive
                                                                                        handler:^(UIAlertAction *x) {
                                                                                          (void)x;
                                                                                          pradio_ios_delete_recording(path.UTF8String);
                                                                                        }]];
                                                  [act addAction:[UIAlertAction actionWithTitle:@"Cancel"
                                                                                          style:UIAlertActionStyleCancel
                                                                                        handler:nil]];
                                                  if (act.popoverPresentationController) {
                                                    act.popoverPresentationController.sourceView = weakSelf.view;
                                                    act.popoverPresentationController.sourceRect =
                                                        CGRectMake(CGRectGetMidX(weakSelf.view.bounds), CGRectGetMidY(weakSelf.view.bounds), 1, 1);
                                                  }
                                                  [weakSelf presentViewController:act animated:YES completion:nil];
                                                }]];
      }
      [sheet addAction:[UIAlertAction actionWithTitle:@"Close" style:UIAlertActionStyleCancel handler:nil]];
      if (sheet.popoverPresentationController) {
        sheet.popoverPresentationController.sourceView = self.view;
        sheet.popoverPresentationController.sourceRect =
            CGRectMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds), 1, 1);
      }
      [self presentViewController:sheet animated:YES completion:nil];
    }
  } else if (sec == 8 && row == 0) {
    char *raw = pradio_ios_export_backup_json();
    if (raw != NULL) {
      NSString *jsonStr = [NSString stringWithUTF8String:raw] ?: @"";
      pradio_ios_free_string(raw);
      NSString *tmpPath = [NSTemporaryDirectory() stringByAppendingPathComponent:@"progressive-radio-backup.json"];
      [jsonStr writeToFile:tmpPath atomically:YES encoding:NSUTF8StringEncoding error:nil];
      NSURL *fileUrl = [NSURL fileURLWithPath:tmpPath];
      UIActivityViewController *vc = [[UIActivityViewController alloc] initWithActivityItems:@[ fileUrl ]
                                                                       applicationActivities:nil];
      if (vc.popoverPresentationController) {
        vc.popoverPresentationController.sourceView = self.view;
        vc.popoverPresentationController.sourceRect =
            CGRectMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds), 1, 1);
      }
      [self presentViewController:vc animated:YES completion:nil];
    }
  } else if (sec == 8 && row == 1) {
    NSString *clip = [UIPasteboard generalPasteboard].string ?: @"";
    UIAlertController *alert =
        [UIAlertController alertControllerWithTitle:@"Import Full Backup"
                                            message:clip.length > 0
                                                        ? @"Restore settings, folders, EQ, alarms & schedules from clipboard JSON?"
                                                        : @"Copy a progressive-radio-backup.json archive to the clipboard first, or paste it below."
                                     preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField *tf) {
      tf.text = clip;
      tf.placeholder = @"Paste backup JSON...";
    }];
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Restore"
                                              style:UIAlertActionStyleDestructive
                                            handler:^(UIAlertAction *a) {
                                              (void)a;
                                              NSString *jsonText = alert.textFields.firstObject.text ?: @"";
                                              if (jsonText.length > 0) {
                                                pradio_ios_import_backup_json(jsonText.UTF8String);
                                              }
                                            }]];
    [self presentViewController:alert animated:YES completion:nil];
  } else if (sec == 8 && row == 2) {
    UIAlertController *alert =
        [UIAlertController alertControllerWithTitle:@"Clear Fingerprint Vault"
                                            message:@"Remove all stored acoustic fingerprints?"
                                     preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Clear"
                                              style:UIAlertActionStyleDestructive
                                            handler:^(UIAlertAction *action) {
                                              (void)action;
                                              pradio_ios_clear_vault();
                                            }]];
    [self presentViewController:alert animated:YES completion:nil];
  } else if (sec == 8 && row == 3) {
    UIAlertController *alert =
        [UIAlertController alertControllerWithTitle:@"Reset All Settings"
                                            message:@"Restore all Progressive Radio settings to defaults?"
                                     preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Reset"
                                              style:UIAlertActionStyleDestructive
                                            handler:^(UIAlertAction *action) {
                                              (void)action;
                                              pradio_ios_reset_settings();
                                            }]];
    [self presentViewController:alert animated:YES completion:nil];
  }
}

@end

#pragma mark - AppDelegate

@interface AppDelegate : UIResponder <UIApplicationDelegate, AVSpeechSynthesizerDelegate>
@property(nonatomic, strong) UIWindow *window;
@property(nonatomic, strong) UITabBarController *tabController;
@property(nonatomic, strong) PRNowPlayingViewController *nowPlayingVC;
@property(nonatomic, strong) PRFavoritesViewController *favoritesVC;
@property(nonatomic, strong) PRExploreViewController *exploreVC;
@property(nonatomic, strong) PRAiMonitorViewController *aiMonitorVC;
@property(nonatomic, strong) PRSettingsViewController *settingsVC;
@property(nonatomic, strong) AVAudioEngine *audioEngine;
@property(nonatomic, strong) AVAudioSourceNode *sourceNode;
@property(nonatomic, strong) AVSpeechSynthesizer *speechSynth;
@property(nonatomic, strong) NSTimer *tickTimer;
@property(nonatomic, assign) BOOL wasPlayingBeforeInterruption;
@property(nonatomic, copy) NSString *lastNowPlayingSignature;
@property(nonatomic, assign) float ttsRate;
@property(nonatomic, assign) float ttsVolume;
@end

@implementation AppDelegate

- (BOOL)application:(UIApplication *)application
    didFinishLaunchingWithOptions:(NSDictionary *)launchOptions {
  (void)application;
  (void)launchOptions;

  NSArray<NSString *> *dirs =
      NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
  NSString *docsDir = dirs.firstObject ?: NSTemporaryDirectory();
  NSArray<NSString *> *caches =
      NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
  NSString *cacheDir = caches.firstObject ?: NSTemporaryDirectory();

  pradio_ios_init(docsDir.UTF8String, cacheDir.UTF8String);

  self.speechSynth = [[AVSpeechSynthesizer alloc] init];
  self.speechSynth.delegate = self;
  self.ttsRate = 1.0f;
  self.ttsVolume = 0.9f;
  self.lastNowPlayingSignature = @"";

  [self setupAudioSession];
  [self setupAudioEngine];
  [self setupRemoteCommands];
  [self setupNotifications];
  [self setupUI];
  [self setupTickTimer];

  return YES;
}

- (void)setupAudioSession {
  NSError *err = nil;
  AVAudioSession *session = [AVAudioSession sharedInstance];
  [session setCategory:AVAudioSessionCategoryPlayback
                  mode:AVAudioSessionModeDefault
               options:0
                 error:&err];
  if (err) {
    NSLog(@"[ProgressiveRadio] AudioSession setCategory error: %@", err);
  }
  err = nil;
  [session setActive:YES error:&err];
  if (err) {
    NSLog(@"[ProgressiveRadio] AudioSession setActive error: %@", err);
  }
}

- (void)setupAudioEngine {
  self.audioEngine = [[AVAudioEngine alloc] init];
  AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000.0
                                                                          channels:2];
  __weak typeof(self) weakSelf = self;
  (void)weakSelf;

  self.sourceNode = [[AVAudioSourceNode alloc]
      initWithFormat:format
         renderBlock:^OSStatus(BOOL *isSilence,
                               const AudioTimeStamp *timestamp,
                               AVAudioFrameCount frameCount,
                               AudioBufferList *outputData) {
           (void)timestamp;
           if (isSilence) *isSilence = NO;
           if (outputData == NULL || outputData->mNumberBuffers == 0) {
             return noErr;
           }
           AVAudioFrameCount frames = frameCount;
           if (frames == 0) {
             return noErr;
           }
           // Pull in chunks up to local buffer capacity with zero ObjC calls.
           float interleaved[4096];
           AVAudioFrameCount remaining = frames;
           AVAudioFrameCount frameOffset = 0;
           const BOOL nonInterleaved = (outputData->mNumberBuffers >= 2);
           float *left = nonInterleaved ? (float *)outputData->mBuffers[0].mData : NULL;
           float *right = nonInterleaved ? (float *)outputData->mBuffers[1].mData : NULL;
           float *monoOrInterleaved = (float *)outputData->mBuffers[0].mData;

           while (remaining > 0) {
             AVAudioFrameCount chunkFrames = remaining;
             if (chunkFrames > 1024) {
               chunkFrames = 1024;
             }
             size_t wantFloats = (size_t)chunkFrames * 2;
             size_t got = pradio_ios_pull_pcm(interleaved, wantFloats);
             size_t gotFrames = got / 2;

             if (nonInterleaved && left != NULL && right != NULL) {
               for (size_t i = 0; i < gotFrames; i++) {
                 left[frameOffset + i] = interleaved[i * 2];
                 right[frameOffset + i] = interleaved[i * 2 + 1];
               }
               for (size_t i = gotFrames; i < chunkFrames; i++) {
                 left[frameOffset + i] = 0.0f;
                 right[frameOffset + i] = 0.0f;
               }
             } else if (monoOrInterleaved != NULL) {
               for (size_t i = 0; i < got; i++) {
                 monoOrInterleaved[frameOffset * 2 + i] = interleaved[i];
               }
               for (size_t i = got; i < wantFloats; i++) {
                 monoOrInterleaved[frameOffset * 2 + i] = 0.0f;
               }
             }
             frameOffset += chunkFrames;
             remaining -= chunkFrames;
           }
           return noErr;
         }];

  [self.audioEngine attachNode:self.sourceNode];
  [self.audioEngine connect:self.sourceNode to:self.audioEngine.mainMixerNode format:format];
  NSError *err = nil;
  if (![self.audioEngine startAndReturnError:&err]) {
    NSLog(@"[ProgressiveRadio] AVAudioEngine start error: %@", err);
  }
}

- (void)setupRemoteCommands {
  MPRemoteCommandCenter *cc = [MPRemoteCommandCenter sharedCommandCenter];
  cc.playCommand.enabled = YES;
  cc.pauseCommand.enabled = YES;
  cc.stopCommand.enabled = YES;
  cc.togglePlayPauseCommand.enabled = YES;
  cc.nextTrackCommand.enabled = YES;
  cc.previousTrackCommand.enabled = YES;
  cc.changePlaybackPositionCommand.enabled = NO;

  __weak typeof(self) weakSelf = self;
  (void)weakSelf;

  [cc.playCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    (void)event;
    pradio_ios_play();
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  [cc.pauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    (void)event;
    pradio_ios_stop();
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  [cc.stopCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    (void)event;
    pradio_ios_stop();
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  [cc.togglePlayPauseCommand
      addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
        (void)event;
        pradio_ios_toggle_play_stop();
        return MPRemoteCommandHandlerStatusSuccess;
      }];
  [cc.nextTrackCommand
      addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
        (void)event;
        pradio_ios_next_station();
        return MPRemoteCommandHandlerStatusSuccess;
      }];
  [cc.previousTrackCommand
      addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
        (void)event;
        pradio_ios_previous_station();
        return MPRemoteCommandHandlerStatusSuccess;
      }];
}

- (void)setupNotifications {
  NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
  [nc addObserver:self
         selector:@selector(onInterruption:)
             name:AVAudioSessionInterruptionNotification
           object:nil];
  [nc addObserver:self
         selector:@selector(onRouteChange:)
             name:AVAudioSessionRouteChangeNotification
           object:nil];
}

- (void)speechSynthesizer:(AVSpeechSynthesizer *)synthesizer
  didStartSpeechUtterance:(AVSpeechUtterance *)utterance {
  (void)synthesizer;
  (void)utterance;
  pradio_ios_set_ducking(1);
}

- (void)speechSynthesizer:(AVSpeechSynthesizer *)synthesizer
 didFinishSpeechUtterance:(AVSpeechUtterance *)utterance {
  (void)synthesizer;
  (void)utterance;
  if (!synthesizer.isSpeaking) {
    pradio_ios_set_ducking(0);
  }
}

- (void)speechSynthesizer:(AVSpeechSynthesizer *)synthesizer
 didCancelSpeechUtterance:(AVSpeechUtterance *)utterance {
  (void)synthesizer;
  (void)utterance;
  if (!synthesizer.isSpeaking) {
    pradio_ios_set_ducking(0);
  }
}

- (void)onInterruption:(NSNotification *)notification {
  NSDictionary *userInfo = notification.userInfo;
  NSInteger type =
      [userInfo[AVAudioSessionInterruptionTypeKey] isKindOfClass:[NSNumber class]]
          ? [userInfo[AVAudioSessionInterruptionTypeKey] integerValue]
          : 0;
  if (type == AVAudioSessionInterruptionTypeBegan) {
    self.wasPlayingBeforeInterruption = self.audioEngine.isRunning;
    [self.audioEngine pause];
  } else if (type == AVAudioSessionInterruptionTypeEnded) {
    NSError *err = nil;
    [[AVAudioSession sharedInstance] setActive:YES error:&err];
    if (self.wasPlayingBeforeInterruption && !self.audioEngine.isRunning) {
      err = nil;
      [self.audioEngine startAndReturnError:&err];
    }
  }
}

- (void)onRouteChange:(NSNotification *)notification {
  NSDictionary *userInfo = notification.userInfo;
  NSInteger reason =
      [userInfo[AVAudioSessionRouteChangeReasonKey] isKindOfClass:[NSNumber class]]
          ? [userInfo[AVAudioSessionRouteChangeReasonKey] integerValue]
          : 0;
  if (reason == AVAudioSessionRouteChangeReasonOldDeviceUnavailable) {
    pradio_ios_stop();
  }
}

- (void)setupUI {
  self.nowPlayingVC = [[PRNowPlayingViewController alloc] init];
  self.favoritesVC = [[PRFavoritesViewController alloc] init];
  self.exploreVC = [[PRExploreViewController alloc] init];
  self.aiMonitorVC = [[PRAiMonitorViewController alloc] init];
  self.settingsVC = [[PRSettingsViewController alloc] init];

  self.nowPlayingVC.tabBarItem =
      [[UITabBarItem alloc] initWithTitle:@"Now Playing"
                                    image:[UIImage systemImageNamed:@"radio"]
                                      tag:0];
  self.favoritesVC.tabBarItem =
      [[UITabBarItem alloc] initWithTitle:@"Favorites"
                                    image:[UIImage systemImageNamed:@"star.fill"]
                                      tag:1];
  self.exploreVC.tabBarItem =
      [[UITabBarItem alloc] initWithTitle:@"Explore"
                                    image:[UIImage systemImageNamed:@"magnifyingglass"]
                                      tag:2];
  self.aiMonitorVC.tabBarItem =
      [[UITabBarItem alloc] initWithTitle:@"AI Monitor"
                                    image:[UIImage systemImageNamed:@"waveform.path.ecg"]
                                      tag:3];
  self.settingsVC.tabBarItem =
      [[UITabBarItem alloc] initWithTitle:@"Settings"
                                    image:[UIImage systemImageNamed:@"gearshape"]
                                      tag:4];

  self.tabController = [[UITabBarController alloc] init];
  self.tabController.viewControllers =
      @[ self.nowPlayingVC, self.favoritesVC, self.exploreVC, self.aiMonitorVC, self.settingsVC ];
  self.tabController.tabBar.tintColor = PRAccentColor();

  self.window = [[UIWindow alloc] initWithFrame:[[UIScreen mainScreen] bounds]];
  self.window.rootViewController = self.tabController;
  [self.window makeKeyAndVisible];
}

- (void)setupTickTimer {
  self.tickTimer = [NSTimer scheduledTimerWithTimeInterval:0.1
                                                    target:self
                                                  selector:@selector(onTick:)
                                                  userInfo:nil
                                                   repeats:YES];
  [[NSRunLoop mainRunLoop] addTimer:self.tickTimer forMode:NSRunLoopCommonModes];
}

- (void)onTick:(NSTimer *)timer {
  (void)timer;
  pradio_ios_tick();

  // Drain pending TTS announcements for AVSpeechSynthesizer.
  for (;;) {
    char *ann = pradio_ios_take_announcement();
    if (ann == NULL) break;
    NSString *text = [NSString stringWithUTF8String:ann];
    pradio_ios_free_string(ann);
    if (text.length > 0) {
      AVSpeechUtterance *utterance = [AVSpeechUtterance speechUtteranceWithString:text];
      float scaledRate = AVSpeechUtteranceDefaultSpeechRate * MAX(0.5f, MIN(2.0f, self.ttsRate));
      utterance.rate = MAX(AVSpeechUtteranceMinimumSpeechRate,
                           MIN(AVSpeechUtteranceMaximumSpeechRate, scaledRate));
      utterance.volume = MAX(0.0f, MIN(1.0f, self.ttsVolume));
      [self.speechSynth speakUtterance:utterance];
    }
  }

  char *jsonC = pradio_ios_copy_state_json();
  if (jsonC == NULL) return;
  NSData *data = [NSData dataWithBytesNoCopy:jsonC
                                      length:strlen(jsonC)
                                freeWhenDone:YES];
  NSError *err = nil;
  NSDictionary *state =
      [NSJSONSerialization JSONObjectWithData:data options:0 error:&err];
  if (![state isKindOfClass:[NSDictionary class]]) return;

  NSDictionary *settings = [state[@"settings"] isKindOfClass:[NSDictionary class]]
                               ? state[@"settings"]
                               : nil;
  NSDictionary *audioSettings = [settings[@"audio"] isKindOfClass:[NSDictionary class]]
                                    ? settings[@"audio"]
                                    : nil;
  BOOL keepScreenOn = [audioSettings[@"keep_screen_on"] isKindOfClass:[NSNumber class]] &&
                      [audioSettings[@"keep_screen_on"] boolValue];
  if ([UIApplication sharedApplication].idleTimerDisabled != keepScreenOn) {
    [UIApplication sharedApplication].idleTimerDisabled = keepScreenOn;
  }
  NSDictionary *ttsSettings = [settings[@"tts"] isKindOfClass:[NSDictionary class]]
                                  ? settings[@"tts"]
                                  : nil;
  if ([ttsSettings[@"rate"] isKindOfClass:[NSNumber class]]) {
    self.ttsRate = [ttsSettings[@"rate"] floatValue];
  }
  if ([ttsSettings[@"volume"] isKindOfClass:[NSNumber class]]) {
    self.ttsVolume = [ttsSettings[@"volume"] floatValue];
  }

  UIViewController *selected = self.tabController.selectedViewController;
  if ([selected isKindOfClass:[PRStateViewController class]]) {
    [(PRStateViewController *)selected applyState:state];
  }

  [self updateNowPlayingInfoCenterWithState:state];
}

- (void)updateNowPlayingInfoCenterWithState:(NSDictionary *)state {
  NSDictionary *station = [state[@"current_station"] isKindOfClass:[NSDictionary class]]
                              ? state[@"current_station"]
                              : nil;
  NSDictionary *track = [state[@"current_track"] isKindOfClass:[NSDictionary class]]
                            ? state[@"current_track"]
                            : nil;
  NSString *playbackState = state[@"playback_state"] ?: @"stopped";
  BOOL playing = [playbackState isEqualToString:@"playing"];
  BOOL active = playing || [playbackState isEqualToString:@"connecting"] ||
                [playbackState isEqualToString:@"buffering"];

  NSString *rawStation = station[@"name"] ?: @"Progressive Radio";
  NSString *translatedStation = [state[@"translated_station_name"] isKindOfClass:[NSString class]]
                                    ? state[@"translated_station_name"]
                                    : @"";
  NSString *stationName = translatedStation.length > 0 ? translatedStation : rawStation;
  NSString *rawTitle = track[@"raw_title"] ?: @"";
  NSString *translatedTitle = [state[@"translated_track_title"] isKindOfClass:[NSString class]]
                                  ? state[@"translated_track_title"]
                                  : @"";
  NSString *title = translatedTitle.length > 0
                        ? translatedTitle
                        : (rawTitle.length > 0 ? rawTitle : stationName);
  NSString *streamTranslation = [state[@"stream_translation"] isKindOfClass:[NSString class]]
                                    ? state[@"stream_translation"]
                                    : @"";
  NSString *album = streamTranslation.length > 0 ? streamTranslation : @"Progressive Radio";
  BOOL recording = [state[@"recording_active"] isKindOfClass:[NSNumber class]]
                       ? [state[@"recording_active"] boolValue]
                       : NO;
  NSString *signature = [NSString stringWithFormat:@"%@|%@|%@|%d|%d", stationName, title, album,
                                                   active ? 1 : 0, recording ? 1 : 0];
  if ([signature isEqualToString:self.lastNowPlayingSignature]) {
    return;
  }
  self.lastNowPlayingSignature = signature;

  NSMutableDictionary *info = [NSMutableDictionary dictionary];
  info[MPMediaItemPropertyTitle] = title.length > 0 ? title : @"Progressive Radio";
  info[MPMediaItemPropertyArtist] = stationName;
  info[MPMediaItemPropertyAlbumTitle] = album;
  info[MPNowPlayingInfoPropertyPlaybackRate] = @(playing ? 1.0 : 0.0);
  info[MPNowPlayingInfoPropertyIsLiveStream] = @YES;
  [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = info;
  [MPNowPlayingInfoCenter defaultCenter].playbackState =
      active ? MPNowPlayingPlaybackStatePlaying : MPNowPlayingPlaybackStateStopped;
}

- (void)applicationDidEnterBackground:(UIApplication *)application {
  (void)application;
  pradio_ios_on_backgrounded();
}

- (void)applicationWillEnterForeground:(UIApplication *)application {
  (void)application;
}

- (void)applicationWillTerminate:(UIApplication *)application {
  (void)application;
  [UIApplication sharedApplication].idleTimerDisabled = NO;
  [self.tickTimer invalidate];
  [self.audioEngine stop];
  pradio_ios_shutdown();
}

@end

#pragma mark - Entry Point

int main(int argc, char *argv[]) {
  @autoreleasepool {
    return UIApplicationMain(argc, argv, nil, NSStringFromClass([AppDelegate class]));
  }
}

#import "UGOverlayWindow.h"

#import <QuartzCore/QuartzCore.h>
#import <math.h>

#import "UGGuardCore.h"

static const CGFloat kUGOverlayWidth = 320.0f;
static const CGFloat kUGOverlayHeight = 480.0f;
static const NSTimeInterval kUGParentTapWindow = 3.0;
static const NSInteger kUGParentTapCount = 7;

/* Vector night scene and sleeping cat. Drawn entirely with UIBezierPath so no
 * image payload is added to the package; laid out for the 240x230 rect the
 * sleep screen gives it. */
static void UGDrawZ(CGFloat x, CGFloat y, CGFloat size, CGFloat lineWidth)
{
    UIBezierPath *path = [UIBezierPath bezierPath];
    [path moveToPoint:CGPointMake(x, y)];
    [path addLineToPoint:CGPointMake(x + size, y)];
    [path addLineToPoint:CGPointMake(x, y + size)];
    [path addLineToPoint:CGPointMake(x + size, y + size)];
    path.lineWidth = lineWidth;
    path.lineCapStyle = kCGLineCapRound;
    path.lineJoinStyle = kCGLineJoinRound;
    [path stroke];
}

@interface UGSleepIllustrationView : UIView
@end

@implementation UGSleepIllustrationView

- (void)drawRect:(CGRect)rect
{
    static const CGFloat kStars[][2] = {
        {0.08f, 0.10f}, {0.24f, 0.05f}, {0.42f, 0.13f}, {0.61f, 0.07f},
        {0.79f, 0.15f}, {0.93f, 0.05f}, {0.14f, 0.32f}, {0.86f, 0.36f},
        {0.05f, 0.58f}, {0.95f, 0.62f}, {0.28f, 0.88f}, {0.74f, 0.93f}
    };
    CGRect bounds = self.bounds;
    CGFloat cx = CGRectGetMidX(bounds);
    CGFloat cy = bounds.size.height * 0.60f;
    UIColor *fur = [UIColor colorWithRed:0.78f green:0.82f blue:0.95f alpha:1.0f];
    UIColor *furLight = [UIColor colorWithRed:0.90f green:0.92f blue:1.00f alpha:1.0f];
    UIColor *shade = [UIColor colorWithRed:0.58f green:0.64f blue:0.86f alpha:1.0f];
    UIColor *pink = [UIColor colorWithRed:0.95f green:0.68f blue:0.78f alpha:1.0f];
    UIColor *ink = [UIColor colorWithRed:0.16f green:0.20f blue:0.40f alpha:1.0f];
    UIColor *zColor = [UIColor colorWithRed:0.82f green:0.88f blue:1.00f alpha:1.0f];

    (void)rect;

    /* Stars: tiny dots and a few four-point sparkles. */
    for (size_t index = 0; index < sizeof(kStars) / sizeof(kStars[0]); index++) {
        CGPoint point = CGPointMake(bounds.size.width * kStars[index][0],
                                    bounds.size.height * kStars[index][1]);
        if (index % 3 == 0) {
            UIBezierPath *sparkle = [UIBezierPath bezierPath];
            [sparkle moveToPoint:CGPointMake(point.x - 3.0f, point.y)];
            [sparkle addLineToPoint:CGPointMake(point.x + 3.0f, point.y)];
            [sparkle moveToPoint:CGPointMake(point.x, point.y - 3.0f)];
            [sparkle addLineToPoint:CGPointMake(point.x, point.y + 3.0f)];
            sparkle.lineWidth = 1.2f;
            sparkle.lineCapStyle = kCGLineCapRound;
            [[UIColor colorWithWhite:1.0f alpha:0.85f] setStroke];
            [sparkle stroke];
        } else {
            UIBezierPath *dot = [UIBezierPath bezierPathWithOvalInRect:
                CGRectMake(point.x - 1.4f, point.y - 1.4f, 2.8f, 2.8f)];
            [[UIColor colorWithWhite:1.0f alpha:0.75f] setFill];
            [dot fill];
        }
    }

    /* Curled body. */
    UIBezierPath *body = [UIBezierPath bezierPathWithOvalInRect:
        CGRectMake(cx - 78.0f, cy - 38.0f, 156.0f, 90.0f)];
    [fur setFill];
    [body fill];

    UIBezierPath *belly = [UIBezierPath bezierPathWithOvalInRect:
        CGRectMake(cx - 52.0f, cy - 16.0f, 104.0f, 52.0f)];
    [furLight setFill];
    [belly fill];

    /* Tail wrapped around the front. */
    UIBezierPath *tail = [UIBezierPath bezierPath];
    [tail moveToPoint:CGPointMake(cx + 58.0f, cy + 10.0f)];
    [tail addCurveToPoint:CGPointMake(cx + 22.0f, cy + 54.0f)
            controlPoint1:CGPointMake(cx + 96.0f, cy + 40.0f)
            controlPoint2:CGPointMake(cx + 62.0f, cy + 60.0f)];
    tail.lineWidth = 15.0f;
    tail.lineCapStyle = kCGLineCapRound;
    [shade setStroke];
    [tail stroke];

    /* Ears behind the head. */
    UIBezierPath *leftOuterEar = [UIBezierPath bezierPath];
    [leftOuterEar moveToPoint:CGPointMake(cx - 86.0f, cy - 56.0f)];
    [leftOuterEar addLineToPoint:CGPointMake(cx - 80.0f, cy - 96.0f)];
    [leftOuterEar addLineToPoint:CGPointMake(cx - 54.0f, cy - 70.0f)];
    [leftOuterEar closePath];
    [fur setFill];
    [leftOuterEar fill];

    UIBezierPath *rightOuterEar = [UIBezierPath bezierPath];
    [rightOuterEar moveToPoint:CGPointMake(cx - 42.0f, cy - 72.0f)];
    [rightOuterEar addLineToPoint:CGPointMake(cx - 18.0f, cy - 94.0f)];
    [rightOuterEar addLineToPoint:CGPointMake(cx - 12.0f, cy - 54.0f)];
    [rightOuterEar closePath];
    [fur setFill];
    [rightOuterEar fill];

    /* Head. */
    UIBezierPath *head = [UIBezierPath bezierPathWithOvalInRect:
        CGRectMake(cx - 90.0f, cy - 80.0f, 80.0f, 72.0f)];
    [fur setFill];
    [head fill];

    UIBezierPath *leftInnerEar = [UIBezierPath bezierPath];
    [leftInnerEar moveToPoint:CGPointMake(cx - 80.0f, cy - 66.0f)];
    [leftInnerEar addLineToPoint:CGPointMake(cx - 77.0f, cy - 87.0f)];
    [leftInnerEar addLineToPoint:CGPointMake(cx - 64.0f, cy - 73.0f)];
    [leftInnerEar closePath];
    [pink setFill];
    [leftInnerEar fill];

    UIBezierPath *rightInnerEar = [UIBezierPath bezierPath];
    [rightInnerEar moveToPoint:CGPointMake(cx - 36.0f, cy - 70.0f)];
    [rightInnerEar addLineToPoint:CGPointMake(cx - 21.0f, cy - 86.0f)];
    [rightInnerEar addLineToPoint:CGPointMake(cx - 17.0f, cy - 62.0f)];
    [rightInnerEar closePath];
    [pink setFill];
    [rightInnerEar fill];

    /* Closed eyes. */
    {
        UIBezierPath *leftEye = [UIBezierPath bezierPath];
        [leftEye moveToPoint:CGPointMake(cx - 72.0f, cy - 44.0f)];
        [leftEye addQuadCurveToPoint:CGPointMake(cx - 54.0f, cy - 44.0f)
                       controlPoint:CGPointMake(cx - 63.0f, cy - 34.0f)];
        leftEye.lineWidth = 3.2f;
        leftEye.lineCapStyle = kCGLineCapRound;
        [ink setStroke];
        [leftEye stroke];

        UIBezierPath *rightEye = [UIBezierPath bezierPath];
        [rightEye moveToPoint:CGPointMake(cx - 42.0f, cy - 44.0f)];
        [rightEye addQuadCurveToPoint:CGPointMake(cx - 24.0f, cy - 44.0f)
                        controlPoint:CGPointMake(cx - 33.0f, cy - 34.0f)];
        rightEye.lineWidth = 3.2f;
        rightEye.lineCapStyle = kCGLineCapRound;
        [ink setStroke];
        [rightEye stroke];
    }

    /* Nose, mouth and whiskers. */
    {
        UIBezierPath *nose = [UIBezierPath bezierPath];
        [nose moveToPoint:CGPointMake(cx - 54.0f, cy - 26.0f)];
        [nose addLineToPoint:CGPointMake(cx - 42.0f, cy - 26.0f)];
        [nose addLineToPoint:CGPointMake(cx - 48.0f, cy - 19.0f)];
        [nose closePath];
        [pink setFill];
        [nose fill];

        UIBezierPath *mouth = [UIBezierPath bezierPath];
        [mouth moveToPoint:CGPointMake(cx - 48.0f, cy - 19.0f)];
        [mouth addQuadCurveToPoint:CGPointMake(cx - 54.0f, cy - 12.0f)
                  controlPoint:CGPointMake(cx - 51.0f, cy - 14.0f)];
        [mouth moveToPoint:CGPointMake(cx - 48.0f, cy - 19.0f)];
        [mouth addQuadCurveToPoint:CGPointMake(cx - 42.0f, cy - 12.0f)
                  controlPoint:CGPointMake(cx - 45.0f, cy - 14.0f)];
        mouth.lineWidth = 1.6f;
        [ink setStroke];
        [mouth stroke];

        UIBezierPath *whiskers = [UIBezierPath bezierPath];
        [whiskers moveToPoint:CGPointMake(cx - 70.0f, cy - 22.0f)];
        [whiskers addLineToPoint:CGPointMake(cx - 92.0f, cy - 26.0f)];
        [whiskers moveToPoint:CGPointMake(cx - 70.0f, cy - 16.0f)];
        [whiskers addLineToPoint:CGPointMake(cx - 92.0f, cy - 14.0f)];
        [whiskers moveToPoint:CGPointMake(cx - 26.0f, cy - 22.0f)];
        [whiskers addLineToPoint:CGPointMake(cx - 4.0f, cy - 26.0f)];
        [whiskers moveToPoint:CGPointMake(cx - 26.0f, cy - 16.0f)];
        [whiskers addLineToPoint:CGPointMake(cx - 4.0f, cy - 14.0f)];
        whiskers.lineWidth = 1.2f;
        [[UIColor colorWithWhite:1.0f alpha:0.65f] setStroke];
        [whiskers stroke];
    }

    /* Front paws tucked under the chin. */
    {
        UIBezierPath *leftPaw = [UIBezierPath bezierPathWithOvalInRect:
            CGRectMake(cx - 66.0f, cy + 2.0f, 36.0f, 18.0f)];
        [furLight setFill];
        [leftPaw fill];

        UIBezierPath *rightPaw = [UIBezierPath bezierPathWithOvalInRect:
            CGRectMake(cx - 34.0f, cy + 6.0f, 36.0f, 18.0f)];
        [furLight setFill];
        [rightPaw fill];
    }

    /* zZz rising from the cat. */
    [zColor setStroke];
    UGDrawZ(cx + 44.0f, cy - 94.0f, 20.0f, 3.5f);
    UGDrawZ(cx + 72.0f, cy - 116.0f, 15.0f, 3.0f);
    UGDrawZ(cx + 96.0f, cy - 134.0f, 11.0f, 2.5f);
}

@end

@interface UGOverlayController ()
- (void)buildInterface;
- (void)buildSleepInterface;
- (void)refreshSubtitle;
- (void)refreshSleepSubtitle;
- (void)handleTitleTap:(UITapGestureRecognizer *)recognizer;
- (void)handleDismissTap:(id)sender;
@end

@implementation UGOverlayController {
    UIView *_contentView;
    CAGradientLayer *_gradientLayer;
    UILabel *_titleLabel;
    UILabel *_subtitleLabel;
    UIView *_ringContainer;
    CAShapeLayer *_ringTrack;
    CAShapeLayer *_ringProgress;
    UILabel *_countdownLabel;
    UIButton *_dismissButton;
    long long _remaining;
    NSInteger _titleTapCount;
    NSTimeInterval _firstTitleTapTime;
    BOOL _testMode;

    UIView *_sleepView;
    CAGradientLayer *_sleepGradientLayer;
    UILabel *_sleepTitleLabel;
    UILabel *_sleepSubtitleLabel;
    UGSleepIllustrationView *_sleepIllustrationView;
    UIButton *_sleepDismissButton;
    int _sleepWakeMinute;
    BOOL _sleepActive;
    BOOL _sleepTestMode;
}

- (void)loadView
{
    UIView *root = [[UIView alloc] initWithFrame:CGRectMake(0.0f, 0.0f,
                                                            kUGOverlayWidth,
                                                            kUGOverlayHeight)];
    root.backgroundColor = [UIColor clearColor];
    self.view = root;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    [self buildInterface];
}

- (BOOL)shouldAutorotate
{
    return NO;
}

- (NSUInteger)supportedInterfaceOrientations
{
    return UIInterfaceOrientationMaskPortrait;
}

- (void)buildInterface
{
    CGRect bounds = self.view.bounds;
    CGFloat centerX = bounds.size.width / 2.0f;

    _contentView = [[UIView alloc] initWithFrame:bounds];
    _contentView.autoresizingMask = UIViewAutoresizingFlexibleWidth |
                                    UIViewAutoresizingFlexibleHeight;
    _contentView.backgroundColor = [UIColor clearColor];
    [self.view addSubview:_contentView];

    _gradientLayer = [CAGradientLayer layer];
    _gradientLayer.frame = bounds;
    _gradientLayer.colors =
        @[(__bridge id)[UIColor colorWithRed:0.84f green:0.92f blue:1.00f alpha:1.0f].CGColor,
          (__bridge id)[UIColor colorWithRed:1.00f green:0.91f blue:0.78f alpha:1.0f].CGColor];
    _gradientLayer.locations = @[@0.0f, @1.0f];
    [_contentView.layer addSublayer:_gradientLayer];

    UIColor *inkColor = [UIColor colorWithRed:0.11f green:0.16f blue:0.32f alpha:1.0f];
    UIColor *accentColor = [UIColor colorWithRed:0.05f green:0.55f blue:0.60f alpha:1.0f];

    _titleLabel = [[UILabel alloc] initWithFrame:CGRectMake(centerX - 144.0f, 56.0f, 288.0f, 40.0f)];
    _titleLabel.backgroundColor = [UIColor clearColor];
    _titleLabel.textColor = inkColor;
    _titleLabel.font = [UIFont boldSystemFontOfSize:24.0f];
    _titleLabel.textAlignment = NSTextAlignmentCenter;
    _titleLabel.adjustsFontSizeToFitWidth = YES;
    _titleLabel.text = @"Pauză de la telefon!";
    _titleLabel.userInteractionEnabled = YES;
    [_contentView addSubview:_titleLabel];

    UITapGestureRecognizer *tap = [[UITapGestureRecognizer alloc]
        initWithTarget:self action:@selector(handleTitleTap:)];
    tap.numberOfTapsRequired = 1;
    [_titleLabel addGestureRecognizer:tap];

    _subtitleLabel = [[UILabel alloc] initWithFrame:CGRectMake(centerX - 144.0f, 100.0f, 288.0f, 46.0f)];
    _subtitleLabel.backgroundColor = [UIColor clearColor];
    _subtitleLabel.textColor = inkColor;
    _subtitleLabel.font = [UIFont systemFontOfSize:15.0f];
    _subtitleLabel.textAlignment = NSTextAlignmentCenter;
    _subtitleLabel.numberOfLines = 2;
    _subtitleLabel.lineBreakMode = NSLineBreakByWordWrapping;
    _subtitleLabel.adjustsFontSizeToFitWidth = YES;
    _subtitleLabel.minimumScaleFactor = 0.8f;
    [_contentView addSubview:_subtitleLabel];

    _ringContainer = [[UIView alloc] initWithFrame:CGRectMake(centerX - 100.0f, 152.0f, 200.0f, 200.0f)];
    _ringContainer.backgroundColor = [UIColor clearColor];
    [_contentView addSubview:_ringContainer];

    _ringTrack = [CAShapeLayer layer];
    _ringTrack.fillColor = [UIColor clearColor].CGColor;
    _ringTrack.strokeColor = [UIColor colorWithRed:0.72f green:0.80f blue:0.90f alpha:1.0f].CGColor;
    _ringTrack.lineWidth = 12.0f;
    [_ringContainer.layer addSublayer:_ringTrack];

    _ringProgress = [CAShapeLayer layer];
    _ringProgress.fillColor = [UIColor clearColor].CGColor;
    _ringProgress.strokeColor = accentColor.CGColor;
    _ringProgress.lineWidth = 12.0f;
    _ringProgress.lineCap = kCALineCapRound;
    _ringProgress.strokeStart = 0.0f;
    _ringProgress.strokeEnd = 1.0f;
    [_ringContainer.layer addSublayer:_ringProgress];

    _countdownLabel = [[UILabel alloc] initWithFrame:CGRectMake(0.0f, 68.0f, 200.0f, 64.0f)];
    _countdownLabel.backgroundColor = [UIColor clearColor];
    _countdownLabel.textColor = inkColor;
    _countdownLabel.font = [UIFont fontWithName:@"HelveticaNeue-Bold" size:42.0f];
    if (!_countdownLabel.font) _countdownLabel.font = [UIFont boldSystemFontOfSize:42.0f];
    _countdownLabel.textAlignment = NSTextAlignmentCenter;
    _countdownLabel.adjustsFontSizeToFitWidth = YES;
    _countdownLabel.text = @"00:00";
    [_ringContainer addSubview:_countdownLabel];

    /* Only the Settings preview shows this button; the real break screen has no
     * tappable control at all. 240x50 at y=386 leaves 44 pt below it inside the
     * 480 pt screen and keeps the touch target above 44 pt. */
    _dismissButton = [UIButton buttonWithType:UIButtonTypeCustom];
    _dismissButton.frame = CGRectMake(centerX - 120.0f, 386.0f, 240.0f, 50.0f);
    _dismissButton.backgroundColor = accentColor;
    _dismissButton.layer.cornerRadius = 25.0f;
    _dismissButton.titleLabel.font = [UIFont boldSystemFontOfSize:17.0f];
    [_dismissButton setTitle:@"Închide" forState:UIControlStateNormal];
    [_dismissButton setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
    [_dismissButton addTarget:self
                       action:@selector(handleDismissTap:)
             forControlEvents:UIControlEventTouchUpInside];
    _dismissButton.hidden = YES;
    [_contentView addSubview:_dismissButton];

    _contentView.hidden = YES;

    [self buildSleepInterface];
}

- (void)buildSleepInterface
{
    CGRect bounds = self.view.bounds;
    CGFloat centerX = bounds.size.width / 2.0f;
    UIColor *light = [UIColor colorWithRed:0.92f green:0.95f blue:1.0f alpha:1.0f];
    UIColor *soft = [UIColor colorWithRed:0.74f green:0.82f blue:0.96f alpha:1.0f];
    UIColor *accent = [UIColor colorWithRed:0.36f green:0.45f blue:0.85f alpha:1.0f];

    _sleepWakeMinute = UG_SLEEP_DEFAULT_END_MINUTE;

    _sleepView = [[UIView alloc] initWithFrame:bounds];
    _sleepView.autoresizingMask = UIViewAutoresizingFlexibleWidth |
                                  UIViewAutoresizingFlexibleHeight;
    _sleepView.backgroundColor = [UIColor clearColor];
    [self.view addSubview:_sleepView];

    _sleepGradientLayer = [CAGradientLayer layer];
    _sleepGradientLayer.frame = bounds;
    _sleepGradientLayer.colors =
        @[(__bridge id)[UIColor colorWithRed:0.04f green:0.06f blue:0.18f alpha:1.0f].CGColor,
          (__bridge id)[UIColor colorWithRed:0.09f green:0.13f blue:0.30f alpha:1.0f].CGColor];
    _sleepGradientLayer.locations = @[@0.0f, @1.0f];
    [_sleepView.layer addSublayer:_sleepGradientLayer];

    _sleepTitleLabel = [[UILabel alloc] initWithFrame:CGRectMake(centerX - 144.0f, 48.0f,
                                                                 288.0f, 40.0f)];
    _sleepTitleLabel.backgroundColor = [UIColor clearColor];
    _sleepTitleLabel.textColor = light;
    _sleepTitleLabel.font = [UIFont boldSystemFontOfSize:26.0f];
    _sleepTitleLabel.textAlignment = NSTextAlignmentCenter;
    _sleepTitleLabel.adjustsFontSizeToFitWidth = YES;
    _sleepTitleLabel.text = @"Noapte bună!";
    _sleepTitleLabel.userInteractionEnabled = YES;
    [_sleepView addSubview:_sleepTitleLabel];

    UITapGestureRecognizer *tap = [[UITapGestureRecognizer alloc]
        initWithTarget:self action:@selector(handleTitleTap:)];
    tap.numberOfTapsRequired = 1;
    [_sleepTitleLabel addGestureRecognizer:tap];

    _sleepSubtitleLabel = [[UILabel alloc] initWithFrame:CGRectMake(centerX - 144.0f, 92.0f,
                                                                   288.0f, 44.0f)];
    _sleepSubtitleLabel.backgroundColor = [UIColor clearColor];
    _sleepSubtitleLabel.textColor = soft;
    _sleepSubtitleLabel.font = [UIFont systemFontOfSize:15.0f];
    _sleepSubtitleLabel.textAlignment = NSTextAlignmentCenter;
    _sleepSubtitleLabel.numberOfLines = 2;
    _sleepSubtitleLabel.lineBreakMode = NSLineBreakByWordWrapping;
    _sleepSubtitleLabel.adjustsFontSizeToFitWidth = YES;
    _sleepSubtitleLabel.minimumScaleFactor = 0.8f;
    [_sleepView addSubview:_sleepSubtitleLabel];

    _sleepIllustrationView = [[UGSleepIllustrationView alloc] initWithFrame:
        CGRectMake(centerX - 120.0f, 146.0f, 240.0f, 230.0f)];
    _sleepIllustrationView.backgroundColor = [UIColor clearColor];
    _sleepIllustrationView.opaque = NO;
    [_sleepView addSubview:_sleepIllustrationView];

    _sleepDismissButton = [UIButton buttonWithType:UIButtonTypeCustom];
    _sleepDismissButton.frame = CGRectMake(centerX - 120.0f, 386.0f, 240.0f, 50.0f);
    _sleepDismissButton.backgroundColor = accent;
    _sleepDismissButton.layer.cornerRadius = 25.0f;
    _sleepDismissButton.titleLabel.font = [UIFont boldSystemFontOfSize:17.0f];
    [_sleepDismissButton setTitle:@"Închide" forState:UIControlStateNormal];
    [_sleepDismissButton setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
    [_sleepDismissButton addTarget:self
                            action:@selector(handleDismissTap:)
                  forControlEvents:UIControlEventTouchUpInside];
    _sleepDismissButton.hidden = YES;
    [_sleepView addSubview:_sleepDismissButton];

    [self refreshSleepSubtitle];
    _sleepView.hidden = YES;
}

- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];

    CGRect ringBounds = _ringContainer.bounds;
    CGPoint center = CGPointMake(CGRectGetMidX(ringBounds), CGRectGetMidY(ringBounds));
    UIBezierPath *ringPath = [UIBezierPath bezierPathWithArcCenter:center
                                                            radius:86.0f
                                                        startAngle:(CGFloat)-M_PI_2
                                                          endAngle:(CGFloat)(1.5 * M_PI)
                                                         clockwise:YES];

    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _gradientLayer.frame = _contentView.bounds;
    _sleepGradientLayer.frame = _sleepView.bounds;
    /* Both shape layers must own the ring container's bounds and sit on its
     * centre, otherwise the scaled arc is drawn around the container's
     * top-left corner and lands off-screen. */
    _ringTrack.bounds = ringBounds;
    _ringTrack.position = center;
    _ringProgress.bounds = ringBounds;
    _ringProgress.position = center;
    _ringTrack.path = ringPath.CGPath;
    _ringProgress.path = ringPath.CGPath;
    [CATransaction commit];
}

- (void)refreshSubtitle
{
    long long minutes;

    if (_testMode) {
        _subtitleLabel.text =
            @"Ecranul de pauză arată așa. Se închide automat în 5 secunde.";
        return;
    }

    minutes = (_remaining + 59) / 60;
    if (minutes < 1) minutes = 1;
    _subtitleLabel.text = [NSString stringWithFormat:
        @"Mai ai %ld minute până poți folosi telefonul.", (long)minutes];
}

- (void)refreshSleepSubtitle
{
    char hhmm[8];

    if (_sleepTestMode) {
        _sleepSubtitleLabel.text =
            @"Ecranul de somn arată așa. Se închide automat în 5 secunde.";
        return;
    }

    if (ug_format_hhmm(_sleepWakeMinute, hhmm, sizeof hhmm) == 0) {
        _sleepSubtitleLabel.text = @"Pisica doarme.";
        return;
    }
    _sleepSubtitleLabel.text = [NSString stringWithFormat:
        @"Pisica doarme până la %s.", hhmm];
}

- (void)updateSleepActive:(BOOL)active wakeMinute:(int)wakeMinute
{
    if (![self isViewLoaded]) [self view];

    _sleepActive = active;
    _sleepWakeMinute = wakeMinute;
    if (active) {
        _contentView.hidden = YES;
        _sleepView.hidden = NO;
        [self refreshSleepSubtitle];
        [_sleepIllustrationView setNeedsDisplay];
    } else {
        _sleepView.hidden = YES;
    }
}

- (void)setSleepTestMode:(BOOL)testMode
{
    if (![self isViewLoaded]) [self view];

    _sleepTestMode = testMode;
    _sleepDismissButton.hidden = !testMode;
    [self refreshSleepSubtitle];
}

- (void)setTestMode:(BOOL)testMode
{
    if (![self isViewLoaded]) [self view];

    _testMode = testMode;
    if (testMode) {
        _contentView.hidden = NO;
        _titleLabel.text = @"Mod de test";
        _dismissButton.hidden = NO;
    } else {
        _titleLabel.text = @"Pauză de la telefon!";
        _dismissButton.hidden = YES;
    }
    [self refreshSubtitle];
}

- (void)updateLocked:(BOOL)locked
           remaining:(long long)remaining
            duration:(long long)duration
{
    if (![self isViewLoaded]) [self view];

    _contentView.hidden = !locked;
    if (locked) _sleepView.hidden = YES;
    if (!locked) {
        _remaining = 0;
        return;
    }

    if (duration <= 0) duration = 1;
    if (remaining < 0) remaining = 0;
    _remaining = remaining;

    {
        char mmss[16];
        if (ug_format_mmss(remaining, mmss, sizeof mmss) == 0) {
            _countdownLabel.text = @"00:00";
        } else {
            _countdownLabel.text = [NSString stringWithUTF8String:mmss];
        }
    }

    [self refreshSubtitle];

    {
        CGFloat fraction = (CGFloat)remaining / (CGFloat)duration;
        if (fraction < 0.0f) fraction = 0.0f;
        if (fraction > 1.0f) fraction = 1.0f;
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        _ringProgress.strokeEnd = fraction;
        [CATransaction commit];
    }
}

/* Seven taps on the title within three seconds open the parent gate. A
 * preview must not: it is nothing but a visual check, and on a fresh install
 * it would open the SpringBoard setup wizard for any child who taps the title. */
- (void)handleTitleTap:(UITapGestureRecognizer *)recognizer
{
    NSTimeInterval now = [NSProcessInfo processInfo].systemUptime;
    (void)recognizer;

    if (_testMode || _sleepTestMode) return;

    if (_titleTapCount == 0 || now - _firstTitleTapTime > kUGParentTapWindow) {
        _titleTapCount = 1;
        _firstTitleTapTime = now;
        return;
    }

    _titleTapCount += 1;
    if (_titleTapCount >= kUGParentTapCount) {
        _titleTapCount = 0;
        [self.delegate overlayControllerDidRequestParentAccess:self];
    }
}

- (void)handleDismissTap:(id)sender
{
    (void)sender;
    [self.delegate overlayControllerDidRequestTestDismiss:self];
}

@end

@implementation UGOverlayWindow

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (!self) return nil;

    _overlayController = [[UGOverlayController alloc] init];
    _overlayController.view.frame = frame;
    self.rootViewController = _overlayController;
    self.windowLevel = UIWindowLevelAlert + 1000.0f;
    self.backgroundColor = [UIColor clearColor];
    self.hidden = YES;
    return self;
}

@end

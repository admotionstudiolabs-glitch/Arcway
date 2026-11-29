#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

#include "common.h"
#include "controller.h"

@interface ArcwayStartPage : NSObject <WKURLSchemeHandler>
@end

@implementation ArcwayStartPage
- (void)webView:(WKWebView *)view startURLSchemeTask:(id<WKURLSchemeTask>)task
{
    (void)view;
    NSURL *url = task.request.URL;
    if (![url.absoluteString isEqualToString:@(arcway_home_url)]) {
        [task didFailWithError:[NSError errorWithDomain:NSURLErrorDomain
                                                  code:NSURLErrorResourceUnavailable userInfo:nil]];
        return;
    }

    NSData *data = [NSData dataWithBytes:arcway_home length:sizeof arcway_home - 1];
    NSURLResponse *response = [[NSURLResponse alloc] initWithURL:url MIMEType:@"text/html"
        expectedContentLength:(NSInteger)data.length textEncodingName:@"UTF-8"];
    [task didReceiveResponse:response];
    [task didReceiveData:data];
    [task didFinish];
}

- (void)webView:(WKWebView *)view stopURLSchemeTask:(id<WKURLSchemeTask>)task
{
    (void)view;
    (void)task;
}
@end

@interface ArcwayBrowser : NSObject <NSApplicationDelegate, WKNavigationDelegate, WKUIDelegate> {
    ArcwayPad _pad;
    BrowserPad _padUi;
}
@property(nonatomic, strong) NSWindow *window;
@property(nonatomic, strong) WKWebView *web;
@property(nonatomic, strong) NSTextField *address;
@property(nonatomic, strong) NSTextField *message;
@property(nonatomic, strong) NSButton *backButton;
@property(nonatomic, strong) NSButton *forwardButton;
@property(nonatomic, strong) NSStackView *controlsPanel;
@property(nonatomic, strong) NSStackView *keyboardPanel;
@property(nonatomic, strong) NSTextField *padAddress;
@property(nonatomic, strong) NSMutableArray<NSButton *> *padCommands;
@property(nonatomic, strong) NSMutableDictionary<NSNumber *, NSButton *> *padKeys;
@property(nonatomic, strong) NSTimer *padTimer;
@property(nonatomic, strong) NSTextField *pageHint;
@end

@implementation ArcwayBrowser

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    (void)notification;
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1080, 680)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    self.window.title = @"Arcway Web";
    self.window.minSize = NSMakeSize(660, 490);
    self.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];

    self.backButton = [self button:@"‹" label:@"Back" action:@selector(back:)];
    self.forwardButton = [self button:@"›" label:@"Forward" action:@selector(forward:)];
    self.address = [[NSTextField alloc] init];
    self.address.placeholderString = @"Enter an address or search";
    self.address.accessibilityLabel = @"Address or search";
    self.address.target = self;
    self.address.action = @selector(go:);
    [self.address setContentHuggingPriority:NSLayoutPriorityDefaultLow
                             forOrientation:NSLayoutConstraintOrientationHorizontal];

    NSStackView *toolbar = [NSStackView stackViewWithViews:@[
        [self button:@"Dashboard" label:@"Return to dashboard" action:@selector(closeBrowser:)],
        self.backButton, self.forwardButton,
        [self button:@"↻" label:@"Reload" action:@selector(reload:)],
        self.address, [self button:@"Go" label:@"Go to address" action:@selector(go:)],
        [self button:@"⌨" label:@"On-screen keyboard" action:@selector(openPadAddress:)],
        [self button:@"Controller" label:@"Controller controls" action:@selector(toggleControls:)]
    ]];
    toolbar.alignment = NSLayoutAttributeCenterY;
    toolbar.distribution = NSStackViewDistributionFill;
    toolbar.spacing = 7;
    toolbar.edgeInsets = NSEdgeInsetsMake(8, 10, 8, 10);

    WKWebViewConfiguration *configuration = [WKWebViewConfiguration new];
    if (@available(macOS 12.3, *)) configuration.preferences.elementFullscreenEnabled = YES;
    [configuration setURLSchemeHandler:[ArcwayStartPage new] forURLScheme:@"arcway"];
    self.web = [[WKWebView alloc] initWithFrame:NSZeroRect configuration:configuration];
    self.web.navigationDelegate = self;
    self.web.UIDelegate = self;
    self.web.allowsBackForwardNavigationGestures = YES;
    [self.web addObserver:self forKeyPath:@"URL" options:0 context:NULL];
    [self.web addObserver:self forKeyPath:@"canGoBack" options:0 context:NULL];
    [self.web addObserver:self forKeyPath:@"canGoForward" options:0 context:NULL];
    self.message = [NSTextField labelWithString:@""];
    self.message.textColor = NSColor.systemOrangeColor;
    self.message.lineBreakMode = NSLineBreakByTruncatingTail;
    self.message.hidden = YES;

    [self setupPadPanels];
    self.pageHint = [NSTextField labelWithString:
        @"Page links    ↑ ↓ Focus · ← → Scroll · A Open · B Controls · Menu Play"];
    self.pageHint.hidden = YES;
    NSStackView *layout = [NSStackView stackViewWithViews:@[
        toolbar, self.web, self.controlsPanel, self.keyboardPanel, self.pageHint, self.message
    ]];
    layout.orientation = NSUserInterfaceLayoutOrientationVertical;
    layout.alignment = NSLayoutAttributeLeading;
    layout.distribution = NSStackViewDistributionFill;
    layout.spacing = 0;
    layout.translatesAutoresizingMaskIntoConstraints = NO;
    NSView *content = self.window.contentView;
    [content addSubview:layout];
    [NSLayoutConstraint activateConstraints:@[
        [layout.leadingAnchor constraintEqualToAnchor:content.leadingAnchor],
        [layout.trailingAnchor constraintEqualToAnchor:content.trailingAnchor],
        [layout.topAnchor constraintEqualToAnchor:content.topAnchor],
        [layout.bottomAnchor constraintEqualToAnchor:content.bottomAnchor],
        [toolbar.widthAnchor constraintEqualToAnchor:layout.widthAnchor],
        [self.web.widthAnchor constraintEqualToAnchor:layout.widthAnchor],
        [self.controlsPanel.widthAnchor constraintEqualToAnchor:layout.widthAnchor],
        [self.keyboardPanel.widthAnchor constraintEqualToAnchor:layout.widthAnchor],
        [toolbar.heightAnchor constraintEqualToConstant:48]
    ]];

    [self installMenus];
    [self refreshNavigation];
    [self.web loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@(arcway_home_url)]]];
    [self.window center];
    [self.window makeKeyAndOrderFront:nil];
    [self.window makeFirstResponder:self.address];
    if (@available(macOS 14, *)) [NSApp activate];
    else [NSApp activateIgnoringOtherApps:YES];
    if (arcway_pad_init(&_pad)) {
        __weak ArcwayBrowser *weakSelf = self;
        self.padTimer = [NSTimer timerWithTimeInterval:0.025 repeats:YES block:^(NSTimer *timer) {
            (void)timer;
            [weakSelf pollPad];
        }];
        [NSRunLoop.mainRunLoop addTimer:self.padTimer forMode:NSRunLoopCommonModes];
    }
}

- (void)dealloc
{
    [self.padTimer invalidate];
    arcway_pad_close(&_pad);
    [self.web removeObserver:self forKeyPath:@"URL"];
    [self.web removeObserver:self forKeyPath:@"canGoBack"];
    [self.web removeObserver:self forKeyPath:@"canGoForward"];
}

- (void)observeValueForKeyPath:(NSString *)keyPath ofObject:(id)object
    change:(NSDictionary<NSKeyValueChangeKey,id> *)change context:(void *)context
{
    (void)keyPath;
    (void)object;
    (void)change;
    (void)context;
    [self refreshNavigation];
}

- (NSButton *)button:(NSString *)title label:(NSString *)label action:(SEL)action
{
    NSButton *button = [NSButton buttonWithTitle:title target:self action:action];
    button.accessibilityLabel = label;
    return button;
}

- (void)setupPadPanels
{
    self.padCommands = [NSMutableArray arrayWithCapacity:COMMAND_COUNT];
    NSMutableArray<NSView *> *commandRows = [NSMutableArray arrayWithObject:
        [NSTextField labelWithString:@"Browser controls    D-pad or stick Move · A Select · Y Keyboard · Menu Play"]];
    for (int row = 0; row < COMMAND_COUNT / COMMAND_COLUMNS; ++row) {
        NSMutableArray<NSView *> *buttons = [NSMutableArray array];
        for (int col = 0; col < COMMAND_COLUMNS; ++col) {
            int index = row * COMMAND_COLUMNS + col;
            NSButton *button = [self padButton:@(arcway_commands[index]) action:@selector(commandClicked:) tag:index];
            [self.padCommands addObject:button];
            [buttons addObject:button];
        }
        [commandRows addObject:[self padRow:buttons]];
    }
    self.controlsPanel = [self padStack:commandRows];

    self.padAddress = [[NSTextField alloc] init];
    self.padAddress.placeholderString = @"Address or search";
    self.padAddress.accessibilityLabel = @"On-screen keyboard text";
    self.padAddress.target = self;
    self.padAddress.action = @selector(submitPadAddress:);
    NSButton *cancel = [self padButton:@"Cancel" action:@selector(cancelPadAddress:) tag:0];
    [self.padAddress setContentHuggingPriority:NSLayoutPriorityDefaultLow
                                forOrientation:NSLayoutConstraintOrientationHorizontal];
    NSStackView *edit = [NSStackView stackViewWithViews:@[self.padAddress, cancel]];
    edit.alignment = NSLayoutAttributeCenterY;
    edit.distribution = NSStackViewDistributionFill;
    edit.spacing = 8;
    NSMutableArray<NSView *> *keyRows = [NSMutableArray arrayWithArray:@[
        [NSTextField labelWithString:@"On-screen keyboard    D-pad Move · A Type · X Delete · B Cancel"], edit
    ]];
    self.padKeys = [NSMutableDictionary dictionary];
    for (int row = 0; row < KEY_ROWS; ++row) {
        NSMutableArray<NSView *> *buttons = [NSMutableArray array];
        for (int col = 0; col < arcway_key_count(row); ++col) {
            int index = row * KEY_COLUMNS + col;
            NSButton *key = [self padButton:@"" action:@selector(keyClicked:) tag:index];
            self.padKeys[@(index)] = key;
            [buttons addObject:key];
        }
        [keyRows addObject:[self padRow:buttons]];
    }
    self.keyboardPanel = [self padStack:keyRows];
    self.controlsPanel.hidden = YES;
    self.keyboardPanel.hidden = YES;
}

- (NSButton *)padButton:(NSString *)title action:(SEL)action tag:(NSInteger)tag
{
    NSButton *button = [NSButton buttonWithTitle:title target:self action:action];
    button.bezelStyle = NSBezelStyleFlexiblePush;
    button.refusesFirstResponder = YES;
    button.tag = tag;
    return button;
}

- (NSStackView *)padRow:(NSArray<NSView *> *)views
{
    NSStackView *row = [NSStackView stackViewWithViews:views];
    row.distribution = NSStackViewDistributionFillEqually;
    row.spacing = 6;
    [row.heightAnchor constraintEqualToConstant:35].active = YES;
    return row;
}

- (NSStackView *)padStack:(NSArray<NSView *> *)rows
{
    NSStackView *panel = [NSStackView stackViewWithViews:rows];
    panel.orientation = NSUserInterfaceLayoutOrientationVertical;
    panel.alignment = NSLayoutAttributeLeading;
    panel.distribution = NSStackViewDistributionFill;
    panel.edgeInsets = NSEdgeInsetsMake(10, 12, 10, 12);
    panel.spacing = 5;
    for (NSView *row in rows)
        [row.widthAnchor constraintEqualToAnchor:panel.widthAnchor constant:-24].active = YES;
    return panel;
}

- (void)refreshPadPanel
{
    if (_padUi.panel == PANEL_CONTROLS) {
        const int selected = _padUi.row * COMMAND_COLUMNS + _padUi.column;
        [self.padCommands enumerateObjectsUsingBlock:^(NSButton *button, NSUInteger index, BOOL *stop) {
            (void)stop;
            button.bezelColor = index == (NSUInteger)selected ? NSColor.controlAccentColor : nil;
        }];
    } else if (_padUi.panel == PANEL_KEYBOARD) {
        const int selected = _padUi.row * KEY_COLUMNS + _padUi.column;
        [self.padKeys enumerateKeysAndObjectsUsingBlock:^(NSNumber *index, NSButton *button, BOOL *stop) {
            (void)stop;
            const int key = index.intValue;
            char letter[2];
            button.title = @(arcway_key_label(&self->_padUi, key / KEY_COLUMNS, key % KEY_COLUMNS, letter));
            button.bezelColor = key == selected ? NSColor.controlAccentColor : nil;
        }];
    }
}

- (void)setPanel:(PadPanel)panel
{
    arcway_set_panel(&_padUi, panel);
    self.controlsPanel.hidden = panel != PANEL_CONTROLS;
    self.keyboardPanel.hidden = panel != PANEL_KEYBOARD;
    self.pageHint.hidden = panel != PANEL_PAGE;
    [self refreshPadPanel];
    if (panel == PANEL_CLOSED || panel == PANEL_PAGE) [self.window makeFirstResponder:self.web];
    if (panel == PANEL_CONTROLS) [self.window makeFirstResponder:nil];
    if (panel == PANEL_KEYBOARD) {
        NSText *editor = self.address.currentEditor;
        self.padAddress.stringValue = editor ? editor.string : self.address.stringValue;
        [self.padAddress selectText:nil];
    }
}

- (void)toggleControls:(id)sender
{
    (void)sender;
    [self setPanel:_padUi.panel == PANEL_CLOSED ? PANEL_CONTROLS : PANEL_CLOSED];
}

- (void)openPadAddress:(id)sender
{
    (void)sender;
    [self setPanel:PANEL_KEYBOARD];
}

- (void)cancelPadAddress:(id)sender
{
    (void)sender;
    [self setPanel:PANEL_CONTROLS];
}

- (void)submitPadAddress:(id)sender
{
    (void)sender;
    NSText *editor = self.padAddress.currentEditor;
    NSString *address = [(editor ? editor.string : self.padAddress.stringValue) copy];
    if (!address.length) return;
    [self navigateAddress:address panel:arcway_panel_after_address(&_padUi)];
}

- (void)editPadAddress:(NSString *)value erase:(BOOL)erase
{
    if (!self.padAddress.currentEditor) [self.window makeFirstResponder:self.padAddress];
    NSTextView *editor = (NSTextView *)self.padAddress.currentEditor;
    const NSRange selection = editor.selectedRange;
    if (erase && !selection.length && selection.location > 0) {
        const NSRange previous = [editor.string rangeOfComposedCharacterSequenceAtIndex:selection.location - 1];
        [editor insertText:@"" replacementRange:previous];
    } else if (selection.length || !erase) {
        NSString *candidate = [editor.string stringByReplacingCharactersInRange:selection withString:value];
        if ([candidate lengthOfBytesUsingEncoding:NSUTF8StringEncoding] <= ARCWAY_ADDRESS_LIMIT)
            [editor insertText:value replacementRange:selection];
    }
}

- (void)pressKeyRow:(int)row column:(int)column
{
    if (row < KEY_ROWS - 1) {
        char letter[2];
        [self editPadAddress:@(arcway_key_label(&_padUi, row, column, letter)) erase:NO];
        if (_padUi.shifted) _padUi.shifted = 0;
        [self refreshPadPanel];
        return;
    }
    switch (column) {
        case KEY_SHIFT: _padUi.shifted = !_padUi.shifted; _padUi.symbols = 0; break;
        case KEY_SYMBOLS: _padUi.symbols = !_padUi.symbols; _padUi.shifted = 0; break;
        case KEY_SPACE: [self editPadAddress:@" " erase:NO]; break;
        case KEY_ERASE: [self editPadAddress:@"" erase:YES]; break;
        case KEY_CLEAR:
            [self.padAddress selectText:nil];
            [self editPadAddress:@"" erase:NO];
            break;
        case KEY_GO: [self submitPadAddress:nil]; break;
    }
    [self refreshPadPanel];
}

- (void)keyClicked:(NSButton *)sender
{
    _padUi.row = (int)sender.tag / KEY_COLUMNS;
    _padUi.column = (int)sender.tag % KEY_COLUMNS;
    [self pressKeyRow:_padUi.row column:_padUi.column];
}

- (void)runCommand:(BrowserCommand)command
{
    switch (command) {
        case COMMAND_ADDRESS: [self setPanel:PANEL_KEYBOARD]; break;
        case COMMAND_BACK: [self back:nil]; break;
        case COMMAND_FORWARD: [self forward:nil]; break;
        case COMMAND_RELOAD: [self reload:nil]; break;
        case COMMAND_PAGE:
            [self setPanel:PANEL_PAGE];
            [self.web evaluateJavaScript:@(arcway_page_action(PAD_DOWN)) completionHandler:nil];
            break;
        case COMMAND_HOME:
            [self.web loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@(arcway_home_url)]]];
            break;
        case COMMAND_PLAY: [self setPanel:PANEL_CLOSED]; break;
        case COMMAND_DASHBOARD: [self closeBrowser:nil]; break;
        case COMMAND_COUNT: break;
    }
}

- (void)commandClicked:(NSButton *)sender
{
    [self runCommand:(BrowserCommand)sender.tag];
}

- (void)pollPad
{
    const BOOL active = NSApp.active;
    const PadInput input = arcway_pad_poll(&_pad, active);
    if (active) {
        NSString *url = self.web.URL.absoluteString;
        const BOOL home = !url || [url isEqualToString:@(arcway_home_url)];
        if (arcway_prefer_pad_on_home(&_padUi, _pad.device != NULL, home))
            [self setPanel:PANEL_CONTROLS];
    }
    [self handlePadInput:input];
}

- (void)handlePadInput:(PadInput)input
{
    if (input == PAD_NONE) return;
    if (input == PAD_PLAY) {
        if (_padUi.panel != PANEL_CLOSED) [self setPanel:PANEL_CLOSED];
        return;
    }
    if (input == PAD_MENU) {
        if (_padUi.panel == PANEL_CLOSED) {
            if (@available(macOS 13, *)) {
                if (self.web.fullscreenState != WKFullscreenStateNotInFullscreen) {
                    [self.web evaluateJavaScript:@"if(document.fullscreenElement)document.exitFullscreen()"
                               completionHandler:nil];
                }
            }
            [self setPanel:PANEL_CONTROLS];
        } else {
            [self setPanel:PANEL_CLOSED];
        }
        return;
    }
    if (_padUi.panel == PANEL_CLOSED) {
        if (input == PAD_KEYBOARD && [self.web.URL.absoluteString isEqualToString:@(arcway_home_url)])
            [self setPanel:PANEL_KEYBOARD];
        return;
    }
    if (_padUi.panel == PANEL_PAGE) {
        if (input == PAD_CANCEL) [self setPanel:PANEL_CONTROLS];
        else if (input == PAD_KEYBOARD) [self setPanel:PANEL_KEYBOARD];
        else {
            const char *script = arcway_page_action(input);
            if (script) [self.web evaluateJavaScript:@(script) completionHandler:nil];
        }
        return;
    }
    switch (input) {
        case PAD_UP: case PAD_DOWN: case PAD_LEFT: case PAD_RIGHT:
            arcway_move_selection(&_padUi, input);
            [self refreshPadPanel];
            break;
        case PAD_SELECT:
            if (_padUi.panel == PANEL_KEYBOARD) [self pressKeyRow:_padUi.row column:_padUi.column];
            else [self runCommand:(BrowserCommand)(_padUi.row * COMMAND_COLUMNS + _padUi.column)];
            break;
        case PAD_CANCEL:
            [self setPanel:_padUi.panel == PANEL_KEYBOARD ? PANEL_CONTROLS : PANEL_CLOSED];
            break;
        case PAD_ERASE:
            if (_padUi.panel == PANEL_KEYBOARD) [self editPadAddress:@"" erase:YES];
            break;
        case PAD_KEYBOARD:
            if (_padUi.panel == PANEL_CONTROLS) [self setPanel:PANEL_KEYBOARD];
            break;
        case PAD_BACK:
            if (_padUi.panel == PANEL_CONTROLS) [self back:nil];
            break;
        case PAD_FORWARD:
            if (_padUi.panel == PANEL_CONTROLS) [self forward:nil];
            break;
        default: break;
    }
}

- (void)installMenus
{
    NSMenu *main = [NSMenu new];
    NSMenuItem *appItem = [NSMenuItem new];
    [main addItem:appItem];
    NSMenu *appMenu = [NSMenu new];
    [appMenu addItemWithTitle:@"Quit Arcway Web" action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;

    NSMenuItem *editItem = [[NSMenuItem alloc] initWithTitle:@"Edit" action:nil keyEquivalent:@""];
    NSMenu *edit = [[NSMenu alloc] initWithTitle:@"Edit"];
    [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    editItem.submenu = edit;
    [main addItem:editItem];

    NSMenuItem *browserItem = [[NSMenuItem alloc] initWithTitle:@"Browser" action:nil keyEquivalent:@""];
    NSMenu *browser = [[NSMenu alloc] initWithTitle:@"Browser"];
    [browser addItemWithTitle:@"Focus Address Bar" action:@selector(focusAddress:) keyEquivalent:@"l"].target = self;
    [browser addItemWithTitle:@"On-Screen Keyboard" action:@selector(openPadAddress:) keyEquivalent:@"k"].target = self;
    NSMenuItem *dismiss = [browser addItemWithTitle:@"Close Controller Controls"
        action:@selector(dismissPadPanel:) keyEquivalent:@"\033"];
    dismiss.keyEquivalentModifierMask = 0;
    dismiss.target = self;
    [browser addItemWithTitle:@"Reload" action:@selector(reload:) keyEquivalent:@"r"].target = self;
    [browser addItemWithTitle:@"Return to Dashboard" action:@selector(closeBrowser:) keyEquivalent:@"w"].target = self;
    browserItem.submenu = browser;
    [main addItem:browserItem];
    NSApp.mainMenu = main;
}

- (void)dismissPadPanel:(id)sender
{
    (void)sender;
    if (_padUi.panel == PANEL_KEYBOARD || _padUi.panel == PANEL_PAGE) [self setPanel:PANEL_CONTROLS];
    else if (_padUi.panel == PANEL_CONTROLS) [self setPanel:PANEL_CLOSED];
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    return item.action != @selector(dismissPadPanel:) || _padUi.panel != PANEL_CLOSED;
}

- (void)closeBrowser:(id)sender { [self.window performClose:sender]; }
- (void)focusAddress:(id)sender { [self.address selectText:sender]; }
- (void)back:(id)sender { (void)sender; [self.web goBack]; }
- (void)forward:(id)sender { (void)sender; [self.web goForward]; }
- (void)reload:(id)sender { (void)sender; [self.web reload]; }

- (void)go:(id)sender
{
    (void)sender;
    NSText *editor = self.address.currentEditor;
    [self navigateAddress:(editor ? editor.string : self.address.stringValue) panel:PANEL_CLOSED];
}

- (void)navigateAddress:(NSString *)address panel:(PadPanel)panel
{
    char target[ARCWAY_URL_CAPACITY];
    if (!arcway_address(address.UTF8String, target)) return;
    NSURL *url = [NSURL URLWithString:@(target)];
    if (!url.host.length) {
        [self showError:@"Enter a valid web address."];
        return;
    }
    [self setPanel:panel];
    [self.web loadRequest:[NSURLRequest requestWithURL:url]];
}

- (void)refreshNavigation
{
    self.backButton.enabled = self.web.canGoBack;
    self.forwardButton.enabled = self.web.canGoForward;
    if (!self.address.currentEditor) {
        NSString *url = self.web.URL.absoluteString;
        self.address.stringValue = arcway_web_url(url.UTF8String) ? url : @"";
    }
}

- (void)showError:(NSString *)description
{
    self.message.stringValue = description;
    self.message.hidden = NO;
}

- (void)webView:(WKWebView *)view decidePolicyForNavigationAction:(WKNavigationAction *)action
    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler
{
    (void)view;
    NSURL *url = action.request.URL;
    NSString *address = url.absoluteString;
    if ((action.targetFrame.mainFrame || !action.targetFrame) && !arcway_web_url(address.UTF8String)
        && ![address isEqualToString:@(arcway_home_url)] && ![address isEqualToString:@"about:blank"]) {
        decisionHandler(WKNavigationActionPolicyCancel);
        return;
    }
    decisionHandler(WKNavigationActionPolicyAllow);
}

- (WKWebView *)webView:(WKWebView *)view createWebViewWithConfiguration:(WKWebViewConfiguration *)configuration
    forNavigationAction:(WKNavigationAction *)action windowFeatures:(WKWindowFeatures *)features
{
    (void)configuration;
    (void)features;
    if (action.navigationType == WKNavigationTypeLinkActivated && arcway_web_url(action.request.URL.absoluteString.UTF8String))
        [view loadRequest:action.request];
    return nil;
}

- (void)webView:(WKWebView *)view didStartProvisionalNavigation:(WKNavigation *)navigation
{
    (void)view;
    (void)navigation;
    self.message.hidden = YES;
}

- (void)webView:(WKWebView *)view didCommitNavigation:(WKNavigation *)navigation
{
    (void)view;
    (void)navigation;
    [self refreshNavigation];
}

- (void)webView:(WKWebView *)view didFinishNavigation:(WKNavigation *)navigation
{
    (void)navigation;
    [self refreshNavigation];
    if (_padUi.panel == PANEL_PAGE)
        [view evaluateJavaScript:@(arcway_page_action(PAD_DOWN)) completionHandler:nil];
}

- (void)webView:(WKWebView *)view didFailProvisionalNavigation:(WKNavigation *)navigation withError:(NSError *)error
{
    (void)view;
    (void)navigation;
    if (error.code != NSURLErrorCancelled) [self showError:error.localizedDescription];
}

- (void)webView:(WKWebView *)view didFailNavigation:(WKNavigation *)navigation withError:(NSError *)error
{
    [self webView:view didFailProvisionalNavigation:navigation withError:error];
}

- (void)webViewWebContentProcessDidTerminate:(WKWebView *)webView
{
    (void)webView;
    [self showError:@"The page stopped responding. Reload to try again."];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender
{
    (void)sender;
    return YES;
}
@end

int main(void)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) ArcwayBrowser *delegate = [ArcwayBrowser new];
        NSApp.delegate = delegate;
        [NSApp run];
    }
    return 0;
}

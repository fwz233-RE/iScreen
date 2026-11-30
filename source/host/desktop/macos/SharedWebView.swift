import AppKit
import WebKit

private final class WindowDragStrip: NSView {
    override func mouseDown(with event: NSEvent) {
        window?.performDrag(with: event)
    }
}

/// Hosts the same bundled page as WebView2, without granting remote pages access to the native bridge.
final class SharedWebView: NSViewController, WKNavigationDelegate, WKScriptMessageHandler {
    enum Page {
        case settings, flyout

        var initialSize: NSSize {
            switch self {
            case .settings: return NSSize(width: 900, height: 490)
            case .flyout: return NSSize(width: 376, height: 260)
            }
        }
    }

    let page: Page
    var onMessage: (([String: Any]) -> Void)?
    var onLoadError: (() -> Void)?
    private let rootURL: URL
    private let pageURL: URL
    private var browser: WKWebView?

    init?(page: Page) {
        guard let resourcePath = Bundle.main.resourcePath else { return nil }
        let root = URL(fileURLWithPath: resourcePath, isDirectory: true).appendingPathComponent("ui", isDirectory: true)
        let index = root.appendingPathComponent("index.html")
        guard FileManager.default.isReadableFile(atPath: index.path),
              var url = URLComponents(url: index, resolvingAgainstBaseURL: true) else { return nil }
        if page == .flyout { url.queryItems = [URLQueryItem(name: "view", value: "flyout")] }
        guard let entry = url.url else { return nil }
        self.page = page
        rootURL = root
        pageURL = entry
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }

    override func loadView() {
        let config = WKWebViewConfiguration()
        config.websiteDataStore = .nonPersistent()
        config.preferences.javaScriptCanOpenWindowsAutomatically = false
        config.userContentController.add(WeakMessageHandler(self), name: "iscreen")
        let browser = WKWebView(frame: NSRect(origin: .zero, size: page.initialSize), configuration: config)
        browser.navigationDelegate = self
        self.browser = browser
        if page == .settings {
            let container = NSView(frame: browser.frame)
            container.autoresizesSubviews = true
            browser.frame = container.bounds
            browser.autoresizingMask = [.width, .height]
            container.addSubview(browser)

            // WKWebView consumes mouse events before NSWindow's
            // isMovableByWindowBackground can see them. A transparent overlay
            // over the custom top strip preserves the original UI while making
            // that strip reliably draggable on macOS.
            let dragStrip = WindowDragStrip(frame: NSRect(x: 116, y: container.bounds.height - 44,
                                                           width: max(0, container.bounds.width - 116), height: 44))
            dragStrip.autoresizingMask = [.width, .minYMargin]
            container.addSubview(dragStrip)
            view = container
        } else {
            view = browser
        }
        browser.loadFileURL(pageURL, allowingReadAccessTo: rootURL)
    }

    func send(_ message: [String: Any]) {
        browser?.callAsyncJavaScript("window.iScreenReceive?.(payload)", arguments: ["payload": message],
                                     in: nil, in: .page, completionHandler: nil)
    }

    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage) {
        guard message.frameInfo.isMainFrame, message.frameInfo.request.url == pageURL,
              let value = message.body as? [String: Any] else { return }
        onMessage?(value)
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction,
                 decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        let allowed = navigationAction.targetFrame?.isMainFrame == true && navigationAction.request.url == pageURL
        decisionHandler(allowed ? .allow : .cancel)
    }

    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        onLoadError?()
    }

    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: Error) {
        onLoadError?()
    }

    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        webView.loadFileURL(pageURL, allowingReadAccessTo: rootURL)
    }

    private final class WeakMessageHandler: NSObject, WKScriptMessageHandler {
        weak var target: SharedWebView?
        init(_ target: SharedWebView) { self.target = target }
        func userContentController(_ controller: WKUserContentController, didReceive message: WKScriptMessage) {
            target?.userContentController(controller, didReceive: message)
        }
    }
}

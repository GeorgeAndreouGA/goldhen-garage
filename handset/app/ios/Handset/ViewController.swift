import UIKit
import WebKit
import Darwin

/// Handset for iPhone and iPad: one full-screen web view with two kinds of page.
///  - the shelf, carried inside the app (the `www` folder), which shows the copy of the library with the PS4 off;
///  - the live Handset page, served by the PS4 itself at the address the user set.
/// Both talk to the phone through one small bridge (see www/native.js for the list of calls).
final class ViewController: UIViewController, WKNavigationDelegate, WKScriptMessageHandlerWithReply {
    private static let paper = UIColor(red: 0xee / 255.0, green: 0xea / 255.0, blue: 0xdd / 255.0, alpha: 1)
    private var web: WKWebView!
    private let defaults = UserDefaults.standard
    private lazy var www: URL = Bundle.main.url(forResource: "www", withExtension: nil)!
    private lazy var version: String = (Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String) ?? ""
    private var consoleIP: String { defaults.string(forKey: "ip") ?? "" }
    private var consolePort: Int { defaults.object(forKey: "port") as? Int ?? 7410 }

    override var preferredStatusBarStyle: UIStatusBarStyle { .darkContent }

    // MARK: - set up

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = Self.paper

        let config = WKWebViewConfiguration()
        config.applicationNameForUserAgent = "HandsetApp/\(version)"
        config.userContentController.addScriptMessageHandler(self, contentWorld: .page, name: "handset")
        web = WKWebView(frame: view.bounds, configuration: config)
        web.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        web.navigationDelegate = self
        web.isOpaque = false
        web.backgroundColor = Self.paper
        web.scrollView.backgroundColor = Self.paper
        web.scrollView.contentInsetAdjustmentBehavior = .never   // the pages handle the safe areas themselves (viewport-fit=cover)
        web.allowsBackForwardNavigationGestures = false
        view.addSubview(web)

        #if DEBUG
        seedDemo()
        loadShelf(stay: ProcessInfo.processInfo.environment["HANDSET_DEMO_STAY"] == "1")
        #else
        loadShelf(stay: false)
        #endif
    }

    private func loadShelf(stay: Bool) {
        let url = stay ? URL(string: www.appendingPathComponent("shelf.html").absoluteString + "#stay")! : www.appendingPathComponent("shelf.html")
        web.loadFileURL(url, allowingReadAccessTo: www)
    }

    private func loadConsole() {
        guard !consoleIP.isEmpty, let url = URL(string: "http://\(consoleIP):\(consolePort)/") else { return }
        // without a limit a PS4 that went off a second ago leaves a blank page for a minute; failing sends the app back to the shelf
        web.load(URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 10))
    }

    // MARK: - which pages may open here

    private func isConsole(_ u: URL?) -> Bool {
        guard let u = u, u.scheme == "http", !consoleIP.isEmpty, u.host == consoleIP else { return false }
        return (u.port ?? 80) == consolePort
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction, decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        guard let url = navigationAction.request.url else { decisionHandler(.cancel); return }
        if url.isFileURL || url.scheme == "about" { decisionHandler(.allow); return }
        if isConsole(url) {
            if url.path == "/api/get" {   // saving a picture or clip: Safari downloads it
                UIApplication.shared.open(url)
                decisionHandler(.cancel)
            } else {
                decisionHandler(.allow)
            }
            return
        }
        if url.scheme == "http" || url.scheme == "https" { UIApplication.shared.open(url) }
        decisionHandler(.cancel)
    }

    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        // The PS4 went off between the check and the load: back to the shelf instead of an error page.
        let failing = (error as NSError).userInfo[NSURLErrorFailingURLErrorKey] as? URL
        if isConsole(failing) { loadShelf(stay: true) }
    }

    // MARK: - the bridge to the pages

    private func allowed(_ frame: WKFrameInfo) -> Bool {
        guard frame.isMainFrame else { return false }
        let o = frame.securityOrigin
        if o.protocol == "file" || o.protocol == "" { return true }   // the shelf
        return o.protocol == "http" && o.host == consoleIP && (o.port == 0 ? 80 : o.port) == consolePort
    }

    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage, replyHandler: @escaping (Any?, String?) -> Void) {
        guard allowed(message.frameInfo), let body = message.body as? [String: Any], let method = body["method"] as? String else {
            replyHandler(nil, "that call is not allowed")
            return
        }
        let args = body["args"] as? [String: Any] ?? [:]
        Task {
            do {
                let r = try await self.call(method, args)
                await MainActor.run { replyHandler(r, nil) }
            } catch {
                let msg = (error as? CallError)?.message ?? error.localizedDescription
                await MainActor.run { replyHandler(nil, msg) }
            }
        }
    }

    private struct CallError: Error { let message: String }

    private func call(_ method: String, _ a: [String: Any]) async throws -> Any {
        switch method {
        case "app.info":
            return ["platform": "ios", "version": version]
        case "store.get":
            let f = try storeURL(a["name"])
            if let s = try? String(contentsOf: f, encoding: .utf8) { return s }
            return NSNull()
        case "store.put":
            guard let text = a["text"] as? String else { throw CallError(message: "nothing to save") }
            try Data(text.utf8).write(to: try storeURL(a["name"]), options: .atomic)
            return true
        case "store.getBin":
            let f = try storeURL(a["name"])
            if let d = try? Data(contentsOf: f) { return d.base64EncodedString() }
            return NSNull()
        case "store.putBin":
            guard let b = a["b64"] as? String, let d = Data(base64Encoded: b) else { throw CallError(message: "nothing to save") }
            try d.write(to: try storeURL(a["name"]), options: .atomic)
            return true
        case "console.get":
            if consoleIP.isEmpty { return NSNull() }
            return ["ip": consoleIP, "port": consolePort]
        case "console.set":
            guard let ip = a["ip"] as? String, let port = (a["port"] as? NSNumber)?.intValue, Net.validIPv4(ip), (1...65535).contains(port) else {
                throw CallError(message: "that is not an address")
            }
            defaults.set(ip, forKey: "ip")
            defaults.set(port, forKey: "port")
            return true
        case "console.probe":
            guard let ip = a["ip"] as? String, let port = (a["port"] as? NSNumber)?.intValue else { return NSNull() }
            if let r = await Net.probe(ip: ip, port: port, timeout: 1.8) { return r }
            return NSNull()
        case "console.find":
            return await Net.find()
        case "nav.shelf":
            await MainActor.run { self.loadShelf(stay: true) }
            return true
        case "nav.console":
            if consoleIP.isEmpty { throw CallError(message: "no PS4 address set yet") }
            await MainActor.run { self.loadConsole() }
            return true
        case "open":
            if let s = a["url"] as? String, let u = URL(string: s), u.scheme == "http" || u.scheme == "https" {
                await MainActor.run { UIApplication.shared.open(u) }
            }
            return true
        default:
            throw CallError(message: "unknown call \(method)")
        }
    }

    // MARK: - files: the copy of the library

    private func storeURL(_ name: Any?) throws -> URL {
        guard let n = name as? String, n.range(of: "^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,79}$", options: .regularExpression) != nil else {
            throw CallError(message: "bad file name")
        }
        let dir = try FileManager.default.url(for: .applicationSupportDirectory, in: .userDomainMask, appropriateFor: nil, create: true).appendingPathComponent("copy", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir.appendingPathComponent(n)
    }

    // MARK: - looking for the PS4 (see Net below)

    // MARK: - test hook (debug builds only)

    #if DEBUG
    /// With HANDSET_DEMO=1 in the environment, starts with a pretend console address and a small copy of the library, so the
    /// shelf can be seen without a PS4. Used by the simulator check in CI. Not part of a release build.
    /// HANDSET_DEMO_IP names another address, and HANDSET_DEMO_STAY=1 opens the shelf the way "Open the shelf" does.
    private func seedDemo() {
        guard ProcessInfo.processInfo.environment["HANDSET_DEMO"] == "1" else { return }
        defaults.set(ProcessInfo.processInfo.environment["HANDSET_DEMO_IP"] ?? "192.168.1.24", forKey: "ip")
        defaults.set(7410, forKey: "port")
        let now = Int(Date().timeIntervalSince1970 * 1000)
        let lib = """
        {"copied":\(now - 3_600_000),"rev":"demo","console":{"ip":"192.168.1.24","port":7410,"fw":"9.00"},"games":[
        {"id":"CUSA10007","name":"Ember Keep","cat":"gd","appVer":"01.05","ver":"01.00","sysVer":"9.00","size":52000000,"patch":true,"patchSize":2000000,"dlc":[{"id":"EXTRA0","name":"Soundtrack","size":900000}],"seen":\(now - 3_600_000),"ic":false},
        {"id":"CUSA10001","name":"Skyline Racer","cat":"gd","appVer":"01.07","ver":"01.00","sysVer":"5.05","size":41000000,"patch":false,"patchSize":0,"dlc":[],"seen":\(now - 3_600_000),"ic":false},
        {"id":"CUSA10002","name":"Hollow Tides","cat":"gd","appVer":"01.00","ver":"01.00","sysVer":"5.05","size":8500000,"patch":false,"patchSize":0,"dlc":[],"seen":\(now - 86_400_000),"ic":false,"gone":true}]}
        """
        if let f = try? storeURL("library.json") { try? Data(lib.utf8).write(to: f, options: .atomic) }
    }
    #endif
}

/// Looking for the PS4 on the Wi-Fi. Plain functions with no state, so they can run on any thread.
enum Net {
    private static let session: URLSession = {
        let c = URLSessionConfiguration.ephemeral
        c.requestCachePolicy = .reloadIgnoringLocalCacheData
        c.waitsForConnectivity = false
        return URLSession(configuration: c)
    }()

    static func validIPv4(_ s: String) -> Bool {
        let p = s.split(separator: ".", omittingEmptySubsequences: false)
        return p.count == 4 && p.allSatisfy { !$0.isEmpty && $0.count <= 3 && Int($0) != nil && Int($0)! <= 255 }
    }

    /// GET /ping, which every Handset answers without a code.
    static func probe(ip: String, port: Int, timeout: TimeInterval) async -> [String: Any]? {
        guard validIPv4(ip), (1...65535).contains(port), let url = URL(string: "http://\(ip):\(port)/ping") else { return nil }
        var req = URLRequest(url: url)
        req.timeoutInterval = timeout
        do {
            let (data, resp) = try await session.data(for: req)
            guard (resp as? HTTPURLResponse)?.statusCode == 200, data.count < 2048,
                  let j = try JSONSerialization.jsonObject(with: data) as? [String: Any], j["app"] as? String == "Handset" else { return nil }
            return ["ip": ip, "port": port, "app": "Handset", "version": j["version"] as? String ?? ""]
        } catch {
            return nil
        }
    }

    /// The first three numbers of this phone's Wi-Fi address ("192.168.1."), or nil if it is not on a private network.
    static func wifiPrefix() -> String? {
        var ifap: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&ifap) == 0, let first = ifap else { return nil }
        defer { freeifaddrs(ifap) }
        var best: String?
        for p in sequence(first: first, next: { $0.pointee.ifa_next }) {
            let ifa = p.pointee
            guard let sa = ifa.ifa_addr, sa.pointee.sa_family == UInt8(AF_INET) else { continue }
            let name = String(cString: ifa.ifa_name)
            guard name.hasPrefix("en") else { continue }   // en0 is the Wi-Fi
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            guard getnameinfo(sa, socklen_t(sa.pointee.sa_len), &host, socklen_t(host.count), nil, 0, NI_NUMERICHOST) == 0 else { continue }
            let n = String(cString: host).split(separator: ".").compactMap { Int($0) }
            guard n.count == 4, n[0] == 10 || (n[0] == 192 && n[1] == 168) || (n[0] == 172 && (16...31).contains(n[1])) else { continue }
            let pre = "\(n[0]).\(n[1]).\(n[2])."
            if name == "en0" { return pre }
            if best == nil { best = pre }
        }
        return best
    }

    /// Asks every address on the phone's /24 for a Handset on port 7410, 48 at a time.
    static func find() async -> [[String: Any]] {
        guard let pre = wifiPrefix() else { return [] }
        var found: [[String: Any]] = []
        var start = 1
        while start <= 254 {
            let end = min(start + 47, 254)
            let batch = await withTaskGroup(of: [String: Any]?.self) { group -> [[String: Any]] in
                for i in start...end {
                    group.addTask { await probe(ip: "\(pre)\(i)", port: 7410, timeout: 0.9) }
                }
                var out: [[String: Any]] = []
                for await r in group { if let r = r { out.append(r) } }
                return out
            }
            found += batch
            start = end + 1
        }
        return found.sorted { ($0["ip"] as? String ?? "") < ($1["ip"] as? String ?? "") }
    }
}

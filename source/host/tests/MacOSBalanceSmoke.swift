import Foundation

private final class BalanceFixture: URLProtocol {
    static var reply: (Int, Data) = (200, Data())
    static var requests = 0

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }

    override func startLoading() {
        precondition(request.url?.absoluteString == "https://api.deepseek.com/user/balance")
        precondition(request.value(forHTTPHeaderField: "Authorization") == "Bearer fixture-key")
        Self.requests += 1
        let (code, body) = Self.reply
        let response = HTTPURLResponse(url: request.url!, statusCode: code, httpVersion: nil, headerFields: nil)!
        client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: body)
        client?.urlProtocolDidFinishLoading(self)
    }

    override func stopLoading() {}
}

@main
struct MacOSBalanceSmoke {
    static func main() {
        let config = URLSessionConfiguration.ephemeral
        config.protocolClasses = [BalanceFixture.self]
        let balance = BalanceController(configuration: config)
        BalanceFixture.reply = (200, Data(#"{"is_available":true,"balance_infos":[{"currency":"CNY","total_balance":"12.34","topped_up_balance":"10.00","granted_balance":"2.34"}]}"#.utf8))
        refresh(balance, expects: "ok")
        precondition(balance.state["dsBalanceDisplay"] as? String == "¥12.34")
        balance.refresh(force: false) { preconditionFailure("A fresh balance must not reload the key") }
        precondition(BalanceFixture.requests == 1)
        BalanceFixture.reply = (401, Data())
        refresh(balance, expects: "error")
        precondition((balance.state["dsBalanceDetail"] as? String)?.contains("401") == true)
        BalanceFixture.reply = (402, Data())
        refresh(balance, expects: "empty")
        precondition(balance.state["dsBalanceDisplay"] as? String == "¥0.00")
        BalanceFixture.reply = (200, Data("not JSON".utf8))
        refresh(balance, expects: "error")
        balance.refresh(force: true) { "" }
        precondition((balance.state["dsBalanceDetail"] as? String)?.contains("钥匙串") == true)
        balance.reset()
        precondition(balance.state["dsBalanceStatus"] as? String == "idle")
        print("PASS macOS balance: success, cache, 401, 402, malformed payload, missing key, reset")
    }

    static func refresh(_ balance: BalanceController, expects status: String) {
        balance.refresh(force: true) { "fixture-key" }
        let deadline = Date().addingTimeInterval(3)
        while balance.state["dsBalanceStatus"] as? String == "loading", Date() < deadline {
            RunLoop.main.run(until: Date().addingTimeInterval(0.01))
        }
        precondition(balance.state["dsBalanceStatus"] as? String == status, "Expected \(status): \(balance.state)")
    }
}

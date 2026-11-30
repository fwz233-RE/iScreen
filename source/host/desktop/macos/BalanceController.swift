import Foundation

private final class RefuseBalanceRedirects: NSObject, URLSessionTaskDelegate {
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }
}

final class BalanceController {
    private enum Status: String { case idle, loading, ok, empty, error }
    private struct Balance: Decodable {
        struct Currency: Decodable {
            let currency: String
            let total_balance: String
            let topped_up_balance: String
            let granted_balance: String
        }
        let is_available: Bool
        let balance_infos: [Currency]?
    }

    var onChange: (() -> Void)?
    private var status = Status.idle
    private var display = ""
    private var detail = ""
    private var updatedAt: Date?
    private var revision = UUID()
    private var task: URLSessionDataTask?
    private let session: URLSession

    init(configuration: URLSessionConfiguration = .ephemeral) {
        configuration.timeoutIntervalForRequest = 8
        configuration.timeoutIntervalForResource = 12
        session = URLSession(configuration: configuration, delegate: RefuseBalanceRedirects(), delegateQueue: nil)
    }

    deinit { session.invalidateAndCancel() }

    var state: [String: Any] {
        ["dsBalanceStatus": status.rawValue, "dsBalanceDisplay": display, "dsBalanceDetail": detail,
         "dsBalanceUpdatedAt": updatedAt?.formatted(date: .omitted, time: .standard) ?? ""]
    }

    func reset() {
        revision = UUID()
        task?.cancel()
        task = nil
        status = .idle
        display = ""
        detail = ""
        updatedAt = nil
    }

    func refresh(force: Bool, key: () -> String) {
        if !force {
            if task != nil { return }
            if let updatedAt, Date().timeIntervalSince(updatedAt) < 60, status == .ok || status == .empty { return }
        }
        let secret = key()
        guard !secret.isEmpty else {
            reset()
            status = .error
            detail = "无法读取钥匙串中的 DeepSeek API Key，请检查授权或重新保存。"
            onChange?()
            return
        }
        task?.cancel()
        let token = UUID()
        revision = token
        var request = URLRequest(url: URL(string: "https://api.deepseek.com/user/balance")!)
        request.setValue("Bearer " + secret, forHTTPHeaderField: "Authorization")
        request.setValue("application/json", forHTTPHeaderField: "Accept")
        status = .loading
        detail = "正在向 DeepSeek 查询账户余额…"
        task = session.dataTask(with: request) { [weak self] data, response, error in
            DispatchQueue.main.async {
                guard let self, self.revision == token else { return }
                self.task = nil
                self.apply(data, statusCode: (response as? HTTPURLResponse)?.statusCode, error: error)
                self.onChange?()
            }
        }
        task?.resume()
        onChange?()
    }

    private func apply(_ data: Data?, statusCode: Int?, error: Error?) {
        status = .error
        switch statusCode {
        case 401:
            detail = "DeepSeek API Key 无效或已撤销（HTTP 401）"
        case 402:
            status = .empty
            display = "¥0.00"
            detail = "DeepSeek 账户余额不足（HTTP 402）"
            updatedAt = Date()
        case 429:
            detail = "查询过于频繁（HTTP 429），请稍后再试"
        case 200:
            guard let data, data.count <= 65536, let result = try? JSONDecoder().decode(Balance.self, from: data) else {
                detail = "余额返回数据解析失败"
                return
            }
            let amounts = (result.balance_infos ?? []).prefix(8)
            status = result.is_available ? .ok : .empty
            display = amounts.isEmpty ? (result.is_available ? "可用" : "¥0.00") : amounts.map { Self.money($0.currency, $0.total_balance) }.joined(separator: " / ")
            detail = amounts.isEmpty ? (result.is_available ? "账户状态正常" : "当前账户无可用余额") : amounts.map {
                "充值 \(Self.money($0.currency, $0.topped_up_balance)) · 赠送 \(Self.money($0.currency, $0.granted_balance))"
            }.joined(separator: "  |  ")
            updatedAt = Date()
        case let code?:
            detail = "余额接口返回异常（HTTP \(code)）"
        case nil:
            detail = (error as? URLError)?.code == .timedOut ? "余额查询超时，请稍后重试" : "无法连接 DeepSeek 接口，请检查网络设置"
        }
    }

    private static func money(_ currency: String, _ amount: String) -> String {
        let code = currency.uppercased()
        let value = String(amount.prefix(32))
        if code == "CNY" || code == "RMB" { return "¥" + value }
        if code == "USD" { return "$" + value }
        return String(code.prefix(12)) + " " + value
    }
}

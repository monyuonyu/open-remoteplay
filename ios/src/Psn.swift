import Foundation

/// JSON in the order it's written in, which is that of Sony's own client: who knows how a console reads it.
indirect enum Json: CustomStringConvertible, ExpressibleByStringLiteral, ExpressibleByIntegerLiteral, ExpressibleByArrayLiteral,
    ExpressibleByDictionaryLiteral {
    case text(String), number(Int64), list([Json]), object([(String, Json)])

    init(stringLiteral s: String) { self = .text(s) }
    init(integerLiteral n: Int64) { self = .number(n) }
    init(arrayLiteral all: Json...) { self = .list(all) }
    init(dictionaryLiteral all: (String, Json)...) { self = .object(all) }

    var description: String {
        switch self {
        case .number(let n): return String(n)
        case .list(let all): return "[" + all.map(\.description).joined(separator: ",") + "]"
        case .object(let all): return "{" + all.map { Json.text($0).description + ":" + $1.description }.joined(separator: ",") + "}"
        case .text(let s):
            // Sony's side can't do with escaped slashes.
            let data = try? JSONSerialization.data(withJSONObject: s, options: [.fragmentsAllowed, .withoutEscapingSlashes])
            return data.map { String(decoding: $0, as: UTF8.self) } ?? "\"\""
        }
    }
}

/// Sony's servers, for a console that isn't at home. docs/01-from-anywhere.md tells how it goes.
/// All of it waits for the network: call it off the main thread.
enum Psn {
    // The tests have their own.
    static var web = "https://web.np.playstation.com/api"
    static var push = "https://mobile-pushcl.np.communication.playstation.net/np/serveraddr"
        + "?version=2.1&fields=keepAliveStatus&keepAliveStatusType=3"

    @discardableResult
    static func fetch(_ url: String, _ token: String, _ body: Json? = nil, method: String? = nil, room: String? = nil) throws -> [String: Any] {
        guard let url = URL(string: url) else { throw Problem(say("Sony's answer couldn't be read")) }
        var request = URLRequest(url: url, timeoutInterval: 15)
        request.setValue("Bearer " + token, forHTTPHeaderField: "Authorization")
        request.setValue("RpNetHttpUtilImpl", forHTTPHeaderField: "User-Agent")
        if let room { request.setValue(room, forHTTPHeaderField: "X-PSN-SESSION-MANAGER-SESSION-IDS") }
        if let body {
            request.httpMethod = "POST"
            request.httpBody = Data(body.description.utf8)
            request.setValue("application/json; charset=utf-8", forHTTPHeaderField: "Content-Type")
        }
        if let method { request.httpMethod = method }
        let (status, answer) = try Web.send(request)
        guard 200..<300 ~= status else { throw Problem(say("PSN refused (%d)", status)) }
        return try Web.object(answer)
    }

    /// The consoles of the account that may be played from afar.
    static func consoles(_ token: String) throws -> [Saved.Far] {
        let list = try fetch(web + "/cloudAssistedNavigation/v2/users/me/clients?platform=PS5&includeFields=device&limit=10&offset=0", token)
        return (list["clients"] as? [[String: Any]] ?? []).compactMap {
            guard let device = $0["device"] as? [String: Any], let name = device["name"] as? String, let number = $0["duid"] as? String,
                  "\(device["enabledFeatures"] ?? "")".contains("remotePlay") else { return nil }
            return Saved.Far(name: name, number: number)
        }
    }

    /// The WebSocket over which PSN tells what happens.
    final class Notices: NSObject, URLSessionWebSocketDelegate {
        private let state = NSCondition()
        private var waiting: [[String: Any]] = []
        private var opened = false, closed = false
        private var session: URLSession!
        private var socket: URLSessionWebSocketTask!

        init(_ token: String) throws {
            super.init()
            guard let host = try Psn.fetch(Psn.push, token)["fqdn"] as? String,
                  let url = URL(string: "wss://\(host)/np/pushNotification") else { throw Problem(say("Sony's answer couldn't be read")) }
            var request = URLRequest(url: url)
            for (field, value) in [
                "Sec-WebSocket-Protocol": "np-pushpacket", "Authorization": "Bearer " + token, "User-Agent": "WebSocket++/0.8.2",
                "X-PSN-APP-TYPE": "REMOTE_PLAY", "X-PSN-APP-VER": "RemotePlay/1.0", "X-PSN-KEEP-ALIVE-STATUS-TYPE": "3",
                "X-PSN-OS-VER": "Windows/10.0", "X-PSN-PROTOCOL-VERSION": "2.1", "X-PSN-RECONNECTION": "false",
            ] { request.setValue(value, forHTTPHeaderField: field) }
            session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: nil)
            socket = session.webSocketTask(with: request)
            socket.maximumMessageSize = 1 << 22
            socket.resume()
            state.lock()
            let end = Date(timeIntervalSinceNow: 15)
            while !opened, !closed, state.wait(until: end) {}
            let open = opened && !closed
            state.unlock()
            guard open else {
                close()
                throw Problem(say("PSN's line for notices can't be reached"))
            }
            listen()
            ping()
        }

        private func listen() {
            socket.receive { [weak self] result in
                guard let self else { return }
                guard case .success(let message) = result else { return self.end() }
                let data: Data
                switch message {
                case .string(let s): data = Data(s.utf8)
                case .data(let d): data = d
                @unknown default: data = Data()
                }
                if let notice = try? JSONSerialization.jsonObject(with: data) as? [String: Any] {
                    self.state.lock()
                    self.waiting.append(notice)
                    self.state.broadcast()
                    self.state.unlock()
                }
                self.listen()
            }
        }

        private func ping() {
            DispatchQueue.global().asyncAfter(deadline: .now() + 5) { [weak self] in
                guard let self, !self.isClosed else { return }
                self.socket.sendPing { _ in }
                self.ping()
            }
        }

        private var isClosed: Bool {
            state.lock()
            defer { state.unlock() }
            return closed
        }

        private func end() {
            state.lock()
            closed = true
            state.broadcast()
            state.unlock()
        }

        /// The next one, or nil when the time is up.
        func next(_ seconds: Double) throws -> [String: Any]? {
            state.lock()
            defer { state.unlock() }
            let end = Date(timeIntervalSinceNow: seconds)
            while waiting.isEmpty {
                if closed { throw Problem(say("PSN closed its line for notices")) }
                if !state.wait(until: end) { return nil }
            }
            return waiting.removeFirst()
        }

        /// To be called in the end: until then the session holds on to this.
        func close() {
            end()
            session.invalidateAndCancel()
        }

        func urlSession(_: URLSession, webSocketTask: URLSessionWebSocketTask, didOpenWithProtocol: String?) {
            state.lock()
            opened = true
            state.broadcast()
            state.unlock()
        }

        func urlSession(_: URLSession, webSocketTask: URLSessionWebSocketTask, didCloseWith: URLSessionWebSocketTask.CloseCode, reason: Data?) {
            end()
        }

        func urlSession(_: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
            let status = (task.response as? HTTPURLResponse)?.statusCode ?? 0
            NSLog("notices ended: %d %@", status, error?.localizedDescription ?? "")
            end()
        }

        func urlSession(_: URLSession, didReceive challenge: URLAuthenticationChallenge,
                        completionHandler: @escaping (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
            Trust.answer(challenge, completionHandler)
        }
    }

    enum Step: Int { case signIn, call, controlPath, streamPath }

    /// Calls the console into a room at PSN, and opens the two paths that a session asks for.
    final class Call: NSObject, RPPaths {
        private struct Message { let action: String, number: Int, request: [String: Any] }
        private struct Place {
            let type: String, address: String, port: Int
            var text: String { "\(address):\(port)" }
        }
        private struct Offer { let number: Int, name: Data, id: Int, places: [Place] }

        private let token: String, console: String
        private let step: (Step) -> Void
        private let notices: Notices
        private let stopping = RPStop()
        private var room = "", account: UInt64 = 0
        private let ours = Call.random(16), ours2 = Call.random(16)
        private var theirs: Data?
        private let name = Call.random(20)
        private let number = Int.random(in: 1...0x7fff)  // the same for both paths
        private var messages: [Message] = []
        private var used = Set<String>()
        private var sent = 0
        /// What went wrong, in words for the person playing. To be read once the session has ended.
        private(set) var trouble: String?

        private static func random(_ size: Int) -> Data { Data((0..<size).map { _ in UInt8.random(in: 0...255) }) }

        init(_ token: String, _ console: String, _ step: @escaping (Step) -> Void) throws {
            self.token = token
            self.console = console
            self.step = step
            notices = try Notices(token)
        }

        private func telling(_ job: () throws -> RPPath) -> RPPath? {
            do { return try job() } catch {
                trouble = error.localizedDescription
                return nil
            }
        }

        func control() -> RPPath? { telling(call) }

        private func call() throws -> RPPath {
            step(.call)
            let me: Json = ["accountId": "me", "deviceUniqueId": "me", "platform": "me",
                            "pushContexts": [["pushContextId": .text(UUID().uuidString.lowercased())]]]
            let made = try fetch(web + "/sessionManager/v1/remotePlaySessions", token, ["remotePlaySessions": [["members": [me]]]])
            guard let session = (made["remotePlaySessions"] as? [[String: Any]])?.first, let id = session["sessionId"] as? String,
                  let member = (session["members"] as? [[String: Any]])?.first, let who = member["accountId"],
                  let whoNumber = UInt64("\(who)") else { throw Problem(say("Sony's answer couldn't be read")) }
            room = id
            account = whoNumber
            let first: Json = ["accountId": .number(Int64(bitPattern: account)), "roomId": 0, "sessionId": .text(room), "clientType": "Windows",
                               "data1": .text(ours.base64EncodedString()), "data2": .text(ours2.base64EncodedString())]
            try fetch(web + "/cloudAssistedNavigation/v2/users/me/commands", token, ["commandDetail": [
                "commandType": "remotePlay", "duid": .text(console), "messageDestination": "SQS",
                "parameters": ["initialParams": .text(first.description)], "platform": "PS5"]])
            var joined = false
            var offer: Offer?
            _ = try wait(40) { notice in
                guard let notice else { return false }
                let data = (notice["body"] as? [String: Any])?["data"] as? [String: Any] ?? [:]
                let kind = notice["dataType"] as? String ?? ""
                if kind.hasSuffix("rps:members:created") {
                    let text = (try? JSONSerialization.data(withJSONObject: data)).map { String(decoding: $0, as: UTF8.self) } ?? ""
                    if text.lowercased().contains(console.lowercased()) { joined = true }
                } else if kind.hasSuffix("rps:customData1:updated"), let secret = Call.twice(data["customData1"]) {
                    theirs = secret
                }
                if offer == nil { offer = try newOffer() }
                return joined && theirs != nil && offer != nil
            }
            guard joined, theirs != nil else {
                throw Problem(say("The PS5 doesn't answer the call. See that no other device is playing on it"))
            }
            guard let offer else { throw Problem(say("The PS5 didn't say where it is")) }
            return try open(offer)
        }

        /// The console's random block comes in Base64, and that in Base64 again.
        private static func twice(_ value: Any?) -> Data? {
            guard let text = value as? String, let once = Data(base64Encoded: text, options: .ignoreUnknownCharacters),
                  let block = Data(base64Encoded: once, options: .ignoreUnknownCharacters), block.count >= 16 else { return nil }
            return block.prefix(16)
        }

        func secrets() -> Data? {
            guard let theirs else { return nil }
            return withUnsafeBytes(of: account.littleEndian) { Data($0) } + ours + ours2 + theirs
        }

        func stream() -> RPPath? {
            telling {
                var offer = try newOffer()
                if offer == nil {
                    _ = try wait(20) { _ in
                        offer = try newOffer()
                        return offer != nil
                    }
                }
                guard let offer else { throw Problem(say("The PS5 won't open the way for the picture")) }
                return try open(offer)
            }
        }

        func stop() { stopping.stop() }

        /// Leaving without a word, the console would turn away everybody for some minutes.
        func close() {
            stop()
            if !room.isEmpty {
                try? send("TERMINATE", next(), [:])
                _ = try? fetch("\(web)/sessionManager/v1/remotePlaySessions/\(room)/members/me", token, method: "DELETE", room: room)
            }
            notices.close()
        }

        private func next() -> Int {
            sent += 1
            return sent
        }

        /// Goes through the notices until `done`, which also gets nil now and then.
        private func wait(_ seconds: Double, _ done: ([String: Any]?) throws -> Bool) throws -> Bool {
            let end = Date(timeIntervalSinceNow: seconds)
            while !stopping.stopped, Date() < end {
                let notice = try notices.next(0.2)
                if let notice { keep(notice) }
                if try done(notice) { return true }
            }
            return false
        }

        private func keep(_ notice: [String: Any]) {
            guard (notice["dataType"] as? String)?.hasSuffix("rps:sessionMessage:created") == true,
                  let data = (notice["body"] as? [String: Any])?["data"] as? [String: Any],
                  let payload = (data["sessionMessage"] as? [String: Any])?["payload"] as? String,
                  let start = payload.range(of: "body=") else { return }
            // When there's nothing to say for this field, not even a value is given.
            let text = payload[start.upperBound...].replacingOccurrences(of: "\"localPeerAddr\":(?=[,}])", with: "\"localPeerAddr\":{}",
                                                                         options: .regularExpression)
            guard let body = try? JSONSerialization.jsonObject(with: Data(text.utf8)) as? [String: Any],
                  let action = body["action"] as? String, let number = body["reqId"] as? Int else { return }
            messages.append(Message(action: action, number: number, request: body["connRequest"] as? [String: Any] ?? [:]))
        }

        private func take(_ action: String) -> Message? {
            messages.firstIndex { $0.action == action }.map { messages.remove(at: $0) }
        }

        /// The console repeats its offers. One that was used is only acknowledged.
        private func newOffer() throws -> Offer? {
            while let m = take("OFFER") {
                guard let id = m.request["sid"] as? Int, let name = Data(base64Encoded: m.request["localHashedId"] as? String ?? ""),
                      name.count == 20 else { continue }
                let places = (m.request["candidate"] as? [[String: Any]] ?? []).compactMap { c -> Place? in
                    guard let address = c["addr"] as? String, !address.contains(":"), let port = c["port"] as? Int else { return nil }
                    return Place(type: c["type"] as? String ?? "", address: address, port: port)
                }
                if used.insert("\(id) \(places.map(\.text).sorted())").inserted {
                    return Offer(number: m.number, name: name, id: id, places: places)
                }
                try send("RESULT", m.number, [:])
            }
            return nil
        }

        private func send(_ action: String, _ number: Int, _ request: Json) throws {
            let body: Json = ["action": .text(action), "reqId": .number(Int64(number)), "error": 0, "connRequest": request]
            try fetch("\(web)/sessionManager/v1/remotePlaySessions/\(room)/sessionMessage", token, [
                "channel": "remote_play:1", "payload": .text("ver=1.0, type=text, body=\(body)"),
                "to": [["accountId": .text(String(account)), "deviceUniqueId": .text(console), "platform": "PS5"]]])
        }

        private func place(_ text: String, _ type: String) -> Place {
            let parts = text.split(separator: ":")
            return Place(type: type, address: parts.first.map(String.init) ?? "", port: parts.count > 1 ? Int(parts[1]) ?? 0 : 0)
        }

        private func json(_ place: Place, from mapped: Place? = nil) -> Json {
            ["type": .text(place.type), "addr": .text(place.address), "mappedAddr": .text(mapped?.address ?? "0.0.0.0"),
             "port": .number(Int64(place.port)), "mappedPort": .number(Int64(mapped?.port ?? 0))]
        }

        private func request(_ offer: Offer, _ nat: Int64, _ places: [Json], _ name: String) -> Json {
            ["sid": .number(Int64(number)), "peerSid": .number(Int64(offer.id)), "skey": .text(Data(count: 16).base64EncodedString()),
             "natType": .number(nat), "candidate": .list(places), "defaultRouteMacAddr": "",
             "localPeerAddr": ["accountId": .text(String(account)), "platform": "REMOTE_PLAY"], "localHashedId": .text(name)]
        }

        private func open(_ offer: Offer) throws -> RPPath {
            step(used.count < 2 ? .controlPath : .streamPath)
            guard let path = RPPath.open() else { throw Problem(say("No direct way to the PS5 from this connection. A VPN to your home would do")) }
            try send("RESULT", offer.number, [:])
            let outside = path.outside().enumerated().map { place($1, $0 == 0 ? "STATIC" : "STUN") }
            let home = place(path.home(), "LOCAL")
            // Without the addresses: how the ports go tells what kind of router is in between.
            NSLog("path %d: ports outside, compared with ours: %@", used.count,
                  outside.isEmpty ? "none" : outside.map { String($0.port - home.port) }.joined(separator: " "))
            let asked = next()
            try send("OFFER", asked, request(offer, 2, (outside + [home]).map { json($0) }, name.base64EncodedString()))
            // A knock that comes before the console has knocked itself can make the router
            // at its home give it another port than the one it told us.
            let heard = try wait(5) { _ in
                let before = messages.count
                messages.removeAll { $0.action == "RESULT" && $0.number == asked }
                return messages.count < before
            }
            Thread.sleep(forTimeInterval: 0.4)
            NSLog("path %d: the console %@ our addresses", used.count, heard ? "has" : "may not have")
            let peer = UInt16(truncatingIfNeeded: offer.id), began = Date()
            let found = path.find(offer.places.map(\.text), name: name, number: UInt16(number), peer: offer.name, peerNumber: peer, until: stopping)
            NSLog("path %d: %@ after %.0f ms, console offered %@", used.count, found == nil ? "nobody answered" : "open",
                  Date().timeIntervalSince(began) * 1000, offer.places.map(\.type).joined(separator: " "))
            guard let found, !stopping.stopped else { throw Problem(say("No direct way to the PS5 from this connection. A VPN to your home would do")) }
            let known = offer.places.first { $0.text == found } ?? place(found, "STATIC")
            // It has to hear which of our addresses it will be talking to.
            let near = known.type == "LOCAL" || found.hasPrefix("192.168.") || found.hasPrefix("10.")
            try send("ACCEPT", next(), request(offer, 0, [json(known, from: near ? home : outside.first ?? home)], ""))
            guard path.settle(found, name: name, number: UInt16(number), peer: offer.name, peerNumber: peer, seconds: 0.7, until: stopping) else {
                throw Problem(say("The way to the PS5 closed again"))
            }
            var accepted = take("ACCEPT")
            if accepted == nil {
                _ = try wait(10) { _ in
                    accepted = take("ACCEPT")
                    return accepted != nil
                }
            }
            guard let accepted else { throw Problem(say("The PS5 doesn't agree on a way")) }
            try send("RESULT", accepted.number, [:])
            return path
        }
    }
}

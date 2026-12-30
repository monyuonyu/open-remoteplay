import Foundation

/// The words for the person playing. The English ones are also the keys of ja.lproj/Localizable.strings.
func say(_ english: String, _ values: CVarArg...) -> String {
    let words = Bundle.main.localizedString(forKey: english, value: nil, table: nil)
    return values.isEmpty ? words : String(format: words, arguments: values)
}

struct Problem: LocalizedError {
    let errorDescription: String?
    var refused = false  // by Sony, and trying the same again won't help
    init(_ text: String, refused: Bool = false) {
        errorDescription = text
        self.refused = refused
    }
}

/// Runs what blocks on a thread of its own: tasks share only a few.
func apart<T>(_ job: @escaping () throws -> T) async throws -> T {
    try await withCheckedThrowingContinuation { done in
        DispatchQueue.global(qos: .userInitiated).async { done.resume(with: Result(catching: job)) }
    }
}

import Foundation
@main struct Test {
    static func main() throws {
        let folder=FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let store=KeyStore(directory:folder)
        defer { try? FileManager.default.removeItem(at:folder) }
        let before=try store.read()
        precondition(before==nil)
        try store.save("test-only-1234567")
        let first=try KeyStore(directory:folder).read()
        precondition(first=="test-only-1234567")
        let attr=try FileManager.default.attributesOfItem(atPath:store.file.path)
        precondition(attr[.posixPermissions] as? Int == 0o600)
        try store.save("another-test-key")
        let second=try store.read()
        precondition(second=="another-test-key")
        precondition(!KeyStore.valid("rtmps://test/key"))
        try store.remove()
        let after=try store.read()
        precondition(after==nil)
        print("PASS: create / 0600 / load / replace / delete")
    }
}

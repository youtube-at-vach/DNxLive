import Foundation
import Darwin

struct KeyStore {
    let directory: URL
    init(directory: URL = URL.applicationSupportDirectory.appendingPathComponent("DNx Live",isDirectory:true)) {
        self.directory=directory
    }
    var file: URL {directory.appendingPathComponent("stream.key")}
    static func valid(_ key:String)->Bool {
        (8...200).contains(key.utf8.count) && key.utf8.allSatisfy {
            (65...90).contains($0) || (97...122).contains($0) || (48...57).contains($0) || $0==45 || $0==95
        }
    }
    enum Issue:Error {case invalid, io}
    func read() throws -> String? {
        let fd=Darwin.open(file.path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK)
        if fd<0 && errno==ENOENT {return nil}
        guard fd>=0 else {throw Issue.io}
        defer {Darwin.close(fd)}
        var st=stat()
        guard fstat(fd,&st)==0, (st.st_mode & S_IFMT)==S_IFREG,
              st.st_uid==geteuid(),st.st_mode & 0o077==0,st.st_size<=200,st.st_size>=8 else {throw Issue.io}
        var bytes=[UInt8](repeating:0,count:Int(st.st_size))
        guard Darwin.read(fd,&bytes,Int(st.st_size))==Int(st.st_size),
              let key=String(bytes:bytes,encoding:.utf8),Self.valid(key) else {throw Issue.invalid}
        return key
    }
    func save(_ key:String) throws {
        guard Self.valid(key) else {throw Issue.invalid}
        try FileManager.default.createDirectory(at:directory,withIntermediateDirectories:true,attributes:[.posixPermissions:0o700])
        var st=stat()
        guard lstat(directory.path,&st)==0, (st.st_mode & S_IFMT)==S_IFDIR,
              st.st_uid==geteuid(), chmod(directory.path,0o700)==0 else {throw Issue.io}
        let tmp=directory.appendingPathComponent(UUID().uuidString)
        let fd=Darwin.open(tmp.path,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0o600)
        guard fd>=0 else {throw Issue.io}
        defer {Darwin.close(fd); unlink(tmp.path)}
        let ok=key.withCString { Darwin.write(fd,$0,key.utf8.count)==key.utf8.count }
        guard ok, fsync(fd)==0,rename(tmp.path,file.path)==0 else {throw Issue.io}
    }
    func remove() throws {
        guard unlink(file.path)==0 || errno==ENOENT else {throw Issue.io}
    }
}

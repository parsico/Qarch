import Foundation
import Darwin

func command(_ executable: String, _ arguments: [String], input: Data? = nil) async throws -> String {
 try await Task.detached {
  let process = Process(), output = Pipe()
  process.executableURL = URL(fileURLWithPath:executable); process.arguments = arguments
  process.standardOutput = output; process.standardError = output
  var env = ProcessInfo.processInfo.environment; env["LC_ALL"] = "C"; process.environment = env
  if let input = input {
   let pipe = Pipe(); process.standardInput = pipe
   try process.run()
   try pipe.fileHandleForWriting.write(contentsOf:input); try pipe.fileHandleForWriting.close()
  } else { try process.run() }
  let watchdog = Task { try? await Task.sleep(nanoseconds:30_000_000_000); if !Task.isCancelled && process.isRunning { process.terminate() } }
  let data = output.fileHandleForReading.readDataToEndOfFile()
  process.waitUntilExit(); watchdog.cancel()
  guard process.terminationStatus == 0 else { throw QarchError("Command failed: " + URL(fileURLWithPath:executable).lastPathComponent) }
  return String(decoding:data,as:UTF8.self)
 }.value
}

@MainActor final class CoreProcess {
 var process: Process?; private var parent: Pipe?; private var output: Pipe?
 private var ready: CheckedContinuation<Void,Error>?; private var buffer = Data()
 var onExit: (() -> Void)?; private var stopping = false
 private let executableOverride: URL?
 init(executable: URL? = nil) { executableOverride = executable }
 var executable: URL { executableOverride ?? Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/QarchCore") }
 func start(_ config: Data) async throws {
  guard process == nil else { throw QarchError("A connection is already active") }
  try Disk.write(config,to:"session.json")
  defer { try? FileManager.default.removeItem(at:Disk.directory.appendingPathComponent("session.json")) }
  let path = Disk.directory.appendingPathComponent("session.json").path
  _ = try await command(executable.path,["check","--config",path])
  let task = Process(), stdin = Pipe(), stdout = Pipe()
  task.executableURL = executable; task.arguments = ["run","--config",path,"--parent-stdin"]
  task.standardInput = stdin; task.standardOutput = stdout; task.standardError = FileHandle.nullDevice
  process = task; parent = stdin; output = stdout; stopping = false; buffer = Data()
  task.terminationHandler = { [weak self] ended in
   Task { @MainActor in
    guard let self = self, self.process === ended else { return }
    self.ready?.resume(throwing:QarchError("The core stopped before it was ready")); self.ready = nil
    self.output?.fileHandleForReading.readabilityHandler = nil
    self.process = nil; self.parent = nil; self.output = nil
    try? FileManager.default.removeItem(at:Disk.directory.appendingPathComponent("session.json"))
    if !self.stopping { self.onExit?() }
   }
  }
  try await withCheckedThrowingContinuation { (continuation: CheckedContinuation<Void,Error>) in
   ready = continuation
   stdout.fileHandleForReading.readabilityHandler = { [weak self] handle in
    let bytes = handle.availableData
    Task { @MainActor in
     guard let self = self, self.process === task else { return }
     self.buffer.append(bytes)
     if self.buffer.count > 65536 { self.failStart("Unexpected core output"); return }
     if self.buffer.contains(10), let message = try? JSONSerialization.jsonObject(with:self.buffer) as? [String:String], message["event"] == "ready" {
      self.ready?.resume(); self.ready = nil
      self.output?.fileHandleForReading.readabilityHandler = nil
     }
    }
   }
   do { try task.run() } catch {
    ready?.resume(throwing:error); ready = nil; process = nil; parent = nil; output = nil
   }
   Task { [weak self] in
    try? await Task.sleep(nanoseconds:12_000_000_000)
    guard let self = self, self.process === task, self.ready != nil else { return }
    self.failStart("The core did not become ready in time")
   }
  }
 }
 private func failStart(_ message: String) {
  ready?.resume(throwing:QarchError(message)); ready = nil
  if process?.isRunning == true { process?.terminate() }
 }
 func stop() async {
  stopping = true
  let task = process
  try? parent?.fileHandleForWriting.close()
  for _ in 0..<40 {
   guard task?.isRunning == true else { break }
   try? await Task.sleep(nanoseconds:50_000_000)
  }
  if let task = task, task.isRunning { task.terminate() }
  for _ in 0..<20 {
   guard task?.isRunning == true else { break }
   try? await Task.sleep(nanoseconds:50_000_000)
  }
  if let task = task, task.isRunning { kill(task.processIdentifier,SIGKILL) }
 }
}

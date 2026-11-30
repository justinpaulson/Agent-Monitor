// Agent Monitor Bluetooth helper.
//
// Follows the daemon's live stream (GET /stream) and forwards each line to the
// paired device over Bluetooth LE, using the Nordic UART Service. It only
// connects to a device that is advertising this Mac's pairing code (see
// daemon/pairing.mjs), which the device learns the first time it is plugged in.
//
// The code is read from the advertisement itself (its manufacturer data), never
// from the device's name: macOS remembers the name a device had the last time
// it connected, so a device since paired with another Mac would still match.
//
// This is a separate little app, not part of the Node daemon, because macOS
// only grants Bluetooth access to an app bundle that declares why it wants it.

import CoreBluetooth
import Foundation

let port = ProcessInfo.processInfo.environment["AGENT_MONITOR_HTTP_PORT"] ?? "47800"
let daemon = "http://127.0.0.1:\(port)"
let serviceUUID = CBUUID(string: "6E400001-B5A3-F393-E0A9-E50E24DCCA9E")
let rxUUID = CBUUID(string: "6E400002-B5A3-F393-E0A9-E50E24DCCA9E")
let retryDelay: TimeInterval = 3

func log(_ message: String) {
  print("\(ISO8601DateFormatter().string(from: Date())) \(message)")
  fflush(stdout)
}

// Everything runs on the main queue, so no locking is needed.
final class Link: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate, URLSessionDataDelegate {
  private var central: CBCentralManager!
  private var peripheral: CBPeripheral?
  private var rx: CBCharacteristic?
  private var deviceName: String?
  private var pairingData: Data?  // what a paired device broadcasts: marker bytes + pairing code

  private var pending: Data?  // newest line not yet sent; older unsent lines are dropped
  private var sending: Data?  // what is left of the line being written
  private var partial = Data()  // stream bytes after the last newline

  private lazy var session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: .main)

  func start() {
    central = CBCentralManager(delegate: self, queue: .main)
    fetchDeviceName()
  }

  // MARK: Daemon

  private func fetchDeviceName() {
    let task = URLSession.shared.dataTask(with: URL(string: "\(daemon)/ble-config")!) { data, _, _ in
      DispatchQueue.main.async {
        let json = data.flatMap { try? JSONSerialization.jsonObject(with: $0) } as? [String: Any]
        guard let name = json?["name"] as? String, let code = Link.pairingBytes(from: name) else {
          DispatchQueue.main.asyncAfter(deadline: .now() + retryDelay) { self.fetchDeviceName() }
          return
        }
        if name != self.deviceName { log("looking for \(name)") }
        self.deviceName = name
        self.pairingData = code
        self.scan()
        self.followStream()
      }
    }
    task.resume()
  }

  private func followStream() {
    partial.removeAll()
    var request = URLRequest(url: URL(string: "\(daemon)/stream")!)
    request.timeoutInterval = 30  // the daemon sends a line every 2 seconds
    session.dataTask(with: request).resume()
  }

  func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
    partial.append(data)
    while let newline = partial.firstIndex(of: 0x0A) {
      pending = partial.subdata(in: partial.startIndex..<partial.index(after: newline))
      partial.removeSubrange(partial.startIndex...newline)
    }
    pump()
  }

  func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
    // The daemon went away (restart, sleep). Start over once it is back.
    DispatchQueue.main.asyncAfter(deadline: .now() + retryDelay) { self.fetchDeviceName() }
  }

  // "AgentMon-5c3486c9" -> FF FF 5C 34 86 C9. FFFF is the manufacturer id
  // reserved for devices without one; the rest is the pairing code.
  static func pairingBytes(from name: String) -> Data? {
    guard let hex = name.split(separator: "-").last, hex.count == 8 else { return nil }
    var bytes: [UInt8] = [0xFF, 0xFF]
    var rest = Substring(hex)
    while !rest.isEmpty {
      guard let byte = UInt8(rest.prefix(2), radix: 16) else { return nil }
      bytes.append(byte)
      rest = rest.dropFirst(2)
    }
    return Data(bytes)
  }

  // MARK: Bluetooth

  func centralManagerDidUpdateState(_ central: CBCentralManager) {
    switch central.state {
    case .poweredOn: scan()
    case .unauthorized: log("Bluetooth access was denied. Allow it in System Settings > Privacy & Security > Bluetooth.")
    case .poweredOff: log("Bluetooth is turned off")
    case .unsupported: log("this Mac has no Bluetooth LE")
    default: log("waiting for Bluetooth (you may need to answer a permission prompt)")
    }
  }

  private func scan() {
    guard central.state == .poweredOn, deviceName != nil, peripheral == nil, !central.isScanning else { return }
    central.scanForPeripherals(withServices: [serviceUUID])
    log("scanning")
  }

  func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
                      advertisementData: [String: Any], rssi RSSI: NSNumber) {
    let broadcast = advertisementData[CBAdvertisementDataManufacturerDataKey] as? Data
    guard let pairingData, broadcast == pairingData, self.peripheral == nil else { return }
    central.stopScan()
    self.peripheral = peripheral
    peripheral.delegate = self
    central.connect(peripheral)
  }

  func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
    peripheral.discoverServices([serviceUUID])
  }

  func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
    guard let service = peripheral.services?.first(where: { $0.uuid == serviceUUID }) else { return drop("service missing") }
    peripheral.discoverCharacteristics([rxUUID], for: service)
  }

  func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
    guard let rx = service.characteristics?.first(where: { $0.uuid == rxUUID }) else { return drop("characteristic missing") }
    self.rx = rx
    log("connected to \(deviceName ?? "device")")
    pump()
  }

  func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
    reset("could not connect")
  }

  func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
    reset("disconnected")
  }

  private func drop(_ reason: String) {
    if let peripheral { central.cancelPeripheralConnection(peripheral) }
    reset(reason)
  }

  private func reset(_ reason: String) {
    if rx != nil { log(reason) }
    peripheral = nil
    rx = nil
    sending = nil
    scan()
  }

  // Writes the newest line in pieces that fit the connection, one at a time.
  private func pump() {
    guard let peripheral, let rx, sending == nil, let line = pending else { return }
    pending = nil
    sending = line
    writeNextPiece(to: peripheral, rx)
  }

  private func writeNextPiece(to peripheral: CBPeripheral, _ rx: CBCharacteristic) {
    guard let rest = sending, !rest.isEmpty else {
      sending = nil
      return pump()
    }
    let size = min(rest.count, peripheral.maximumWriteValueLength(for: .withResponse))
    peripheral.writeValue(rest.prefix(size), for: rx, type: .withResponse)
    sending = rest.dropFirst(size)
  }

  func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
    if error != nil {
      sending = nil  // give up on this line; the next one arrives within 2 seconds
      return pump()
    }
    guard let rx else { return }
    writeNextPiece(to: peripheral, rx)
  }
}

let link = Link()
link.start()
RunLoop.main.run()

// Copyright (c) Meta Platforms, Inc. and affiliates.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// The Mac as a Bluetooth peripheral for Link setup: the BlueZ half of
// linux/src/musegadget/ble_server.py, over CoreBluetooth. charm.py runs it and
// talks to it in lines. In: "tx HEX", "quit". Out: "ready", "mtu N", "rx HEX",
// "gone" (the phone left), "error TEXT".
//
// Unlike BlueZ, macOS advertises no manufacturer data (the paired flag, which
// is informational) and cannot drop a connection itself.

import CoreBluetooth
import Foundation

let serviceID = CBUUID(string: "7fdd3d1c-38ea-46cf-8b46-314ecf5f240c")
let rxID = CBUUID(string: "4d593029-28a2-4a6e-a1f0-3c2d5e8f9b01")
let txID = CBUUID(string: "d75dc4ca-7b2b-4e9c-8f0a-1d2e3f4a5b6c")

func say(_ line: String) {
    FileHandle.standardOutput.write((line + "\n").data(using: .utf8)!)
}

func bytes(_ hex: String) -> Data? {
    guard hex.count % 2 == 0 else { return nil }
    var out = Data(), at = hex.startIndex
    while at < hex.endIndex {
        let next = hex.index(at, offsetBy: 2)
        guard let b = UInt8(hex[at..<next], radix: 16) else { return nil }
        out.append(b)
        at = next
    }
    return out
}

final class Peripheral: NSObject, CBPeripheralManagerDelegate {
    let name: String
    var manager: CBPeripheralManager!
    let tx = CBMutableCharacteristic(type: txID, properties: [.read, .notify], value: nil, permissions: [.readable])
    let rx = CBMutableCharacteristic(type: rxID, properties: [.write, .writeWithoutResponse], value: nil,
                                     permissions: [.writeable])
    var waiting: [Data] = []
    var last = Data()

    init(name: String) {
        self.name = name
        super.init()
        manager = CBPeripheralManager(delegate: self, queue: .main)
    }

    func peripheralManagerDidUpdateState(_ p: CBPeripheralManager) {
        switch p.state {
        case .poweredOn:
            let service = CBMutableService(type: serviceID, primary: true)
            service.characteristics = [rx, tx]
            p.removeAllServices()
            p.add(service)
        case .poweredOff: say("error Bluetooth is off: turn it on in Control Center.")
        case .unauthorized:
            say("error macOS blocks Bluetooth for the charm: allow Charm preview in "
                + "System Settings > Privacy & Security > Bluetooth, then run this again.")
        case .unsupported: say("error this Mac can't act as a Bluetooth LE device.")
        default: break
        }
    }

    func peripheralManager(_ p: CBPeripheralManager, didAdd service: CBService, error: Error?) {
        if let error = error { return say("error Bluetooth service: \(error.localizedDescription)") }
        p.startAdvertising([CBAdvertisementDataLocalNameKey: name, CBAdvertisementDataServiceUUIDsKey: [serviceID]])
    }

    func peripheralManagerDidStartAdvertising(_ p: CBPeripheralManager, error: Error?) {
        say(error.map { "error Bluetooth advertising: \($0.localizedDescription)" } ?? "ready")
    }

    func peripheralManager(_ p: CBPeripheralManager, didReceiveWrite requests: [CBATTRequest]) {
        for r in requests {
            say("mtu \(r.central.maximumUpdateValueLength + 3)")
            if let v = r.value { say("rx " + v.map { String(format: "%02x", $0) }.joined()) }
        }
        if let first = requests.first { p.respond(to: first, withResult: .success) }
    }

    func peripheralManager(_ p: CBPeripheralManager, didReceiveRead r: CBATTRequest) {
        guard r.offset <= last.count else { return p.respond(to: r, withResult: .invalidOffset) }
        r.value = last.subdata(in: r.offset..<last.count)
        p.respond(to: r, withResult: .success)
    }

    func peripheralManager(_ p: CBPeripheralManager, central: CBCentral,
                           didUnsubscribeFrom c: CBCharacteristic) {
        waiting.removeAll()
        say("gone")
    }

    func peripheralManagerIsReady(toUpdateSubscribers p: CBPeripheralManager) { flush() }

    func send(_ packet: Data) {
        waiting.append(packet)
        flush()
    }

    private func flush() {
        while let packet = waiting.first, manager.updateValue(packet, for: tx, onSubscribedCentrals: nil) {
            last = packet
            waiting.removeFirst()
        }
    }
}

setvbuf(stdout, nil, _IOLBF, 0)
let peripheral = Peripheral(name: CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "MuseGadget")
Thread.detachNewThread {
    while let line = readLine() {
        if line == "quit" { break }
        if line.hasPrefix("tx "), let packet = bytes(String(line.dropFirst(3))) {
            DispatchQueue.main.async { peripheral.send(packet) }
        }
    }
    exit(0)   // told to, or charm.py is gone
}
RunLoop.main.run()

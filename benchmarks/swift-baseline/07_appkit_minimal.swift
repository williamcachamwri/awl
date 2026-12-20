import AppKit

let rect = NSRect(x: 0, y: 0, width: 640, height: 480)
let str = NSString(string: "Awl Swift Baseline")
if rect.size.width != 640 || str.length != 18 {
    fatalError("unexpected AppKit/Foundation values")
}

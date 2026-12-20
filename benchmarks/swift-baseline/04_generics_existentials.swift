protocol Shape {
    func area() -> Double
}

struct Rect: Shape {
    var w: Double
    var h: Double
    func area() -> Double { w * h }
}

struct Circle: Shape {
    var r: Double
    func area() -> Double { 3.141592653589793 * r * r }
}

@inline(never)
func sumExistential(_ shapes: [any Shape]) -> Double {
    var total = 0.0
    for s in shapes {
        total += s.area()
    }
    return total
}

@inline(never)
func sumConcrete(_ rects: [Rect]) -> Double {
    var total = 0.0
    for r in rects {
        total += r.area()
    }
    return total
}

var shapes: [any Shape] = []
var rects: [Rect] = []
shapes.reserveCapacity(100000)
rects.reserveCapacity(100000)
for i in 1...100000 {
    let v = Double(i % 97 + 1)
    let r = Rect(w: v, h: v + 1.0)
    rects.append(r)
    if i % 2 == 0 {
        shapes.append(r)
    } else {
        shapes.append(Circle(r: v))
    }
}

var acc = 0.0
for _ in 0..<20 {
    acc += sumExistential(shapes) + sumConcrete(rects)
}
if acc <= 0.0 {
    fatalError("unexpected")
}

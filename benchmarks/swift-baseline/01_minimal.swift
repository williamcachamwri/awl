@main
struct MinimalMain {
    static func main() {
        var acc: Int64 = 0
        for i in 1...100 {
            acc &+= Int64(i)
        }
        if acc != 5050 {
            fatalError("unexpected sum")
        }
    }
}

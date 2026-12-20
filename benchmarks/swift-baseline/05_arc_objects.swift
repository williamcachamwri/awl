final class Node {
    var value: Int64
    var next: Node?
    init(value: Int64, next: Node?) {
        self.value = value
        self.next = next
    }
}

@inline(never)
func sumOwned(_ head: Node?) -> Int64 {
    var cur = head
    var total: Int64 = 0
    while let node = cur {
        total &+= node.value
        cur = node.next
    }
    return total
}

@inline(never)
func readBorrowing(_ node: borrowing Node) -> Int64 {
    return node.value
}

var head: Node? = nil
for i in 1...10000 {
    head = Node(value: Int64(i), next: head)
}

var sum: Int64 = 0
for _ in 0..<500 {
    sum &+= sumOwned(head)
    if let h = head {
        sum &+= readBorrowing(h)
    }
}
if sum == 0 {
    fatalError("unexpected")
}

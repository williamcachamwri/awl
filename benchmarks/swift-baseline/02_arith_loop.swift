import Foundation

@inline(never)
func countPrimes(limit: Int) -> Int {
    var count = 0
    var n = 2
    while n <= limit {
        var isPrime = true
        var d = 2
        while d * d <= n {
            if n % d == 0 {
                isPrime = false
                break
            }
            d += 1
        }
        if isPrime {
            count += 1
        }
        n += 1
    }
    return count
}

let result = countPrimes(limit: 200000)
if result != 17984 {
    fatalError("wrong prime count: \(result)")
}

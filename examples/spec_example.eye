// Программа из п. 7.5 спецификации. Ожидаемый вывод: 20 затем 10
const int N = 5;

object Point {
    int x;
    int y;
}

func sum(int a, int b): int {
    return a + b;
}

func main(): int {
    Point p = {20, 10};
    array<int, N> arr;
    int i = 0;
    while (i < N) {
        arr[i] = sum(p.x, i);
        i = i + 1;
    }
    print(arr[0]);
    print_endl();
    print(p.y);
    print_endl();
    return 0;
}

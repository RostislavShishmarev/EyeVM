// Рекурсия. Ожидаемый вывод: 3628800
func fact(int n): int {
    if (n <= 1) {
        return 1;
    }
    return n * fact(n - 1);
}

func main(): int {
    print(fact(10));
    print_endl();
    return 0;
}

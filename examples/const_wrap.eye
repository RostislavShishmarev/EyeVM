// Переполнение по модулю 2^64 (п. 3.3).
// Ожидаемый вывод: -9223372036854775808 дважды
func main(): int {
    int big = 9223372036854775807;
    int wrapped = big + 1;
    print(wrapped);
    print_endl();
    print(9223372036854775807 + 1);
    print_endl();
    return 0;
}

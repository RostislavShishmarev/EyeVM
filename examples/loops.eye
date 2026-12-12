// while + if/else + полные && . Ожидаемый вывод: 10
func main(): int {
    int i = 0;
    int sum = 0;
    while (i < 10) {
        if (i % 2 == 0 && i != 4) {
            sum = sum + i;
        } else {
            sum = sum - 1;
        }
        i = i + 1;
    }
    print(sum);
    print_endl();
    return 0;
}

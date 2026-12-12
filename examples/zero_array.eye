// Граничный случай: массив нулевой длины. Ожидаемый вывод: ok
func main(): int {
    array<int, 0> empty;
    free(empty);
    print("ok");
    print_endl();
    return 0;
}

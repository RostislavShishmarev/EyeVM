// Массив в куче, заполнение и сумма. Ожидаемый вывод: 30
const int N = 5;

func main(): int {
    array<int, N> arr;
    int i = 0;
    while (i < N) {
        arr[i] = i * i;
        i = i + 1;
    }
    int total = 0;
    i = 0;
    while (i < N) {
        total = total + arr[i];
        i = i + 1;
    }
    print(total);
    print_endl();
    free(arr);
    return 0;
}

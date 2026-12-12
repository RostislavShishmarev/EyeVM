// Компилируется, в VM даёт RunArrayBounds (208).
func main(): int {
    array<int, 5> arr;
    int i = 7;
    print(arr[i]);
    free(arr);
    return 0;
}

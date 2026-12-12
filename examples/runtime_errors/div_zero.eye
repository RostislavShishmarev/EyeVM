// Компилируется, в VM даёт RunDivZero (206).
func main(): int {
    int z = 0;
    int a = 10 / z;
    print(a);
    return 0;
}

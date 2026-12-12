// Объект, смещения полей. Ожидаемый вывод: 11 затем 10
object Point {
    int x;
    int y;
}

func main(): int {
    Point p = {20, 10};
    p.x = p.y + 1;
    print(p.x);
    print_endl();
    print(p.y);
    print_endl();
    free(p);
    return 0;
}

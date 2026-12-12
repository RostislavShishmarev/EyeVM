// Граничный случай: объект без полей. Ожидаемый вывод: ok
object Empty {
}

func main(): int {
    Empty e = {};
    free(e);
    print("ok");
    print_endl();
    return 0;
}

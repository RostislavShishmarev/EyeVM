// Строковая константа и array<char,N>. Ожидаемый вывод: Hello!World
const string GREETING = "Hello!";

func main(): int {
    print(GREETING);
    array<char, 5> name = {'W', 'o', 'r', 'l', 'd'};
    print(name);
    print_endl();
    free(name);
    return 0;
}

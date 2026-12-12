// Параметры-массив и bool, возврат char. Ожидаемый вывод: H затем 5
func add(int a, int b): int {
    return a + b;
}

func pick(array<char, 5> abra, bool kadabra): char {
    if (kadabra) {
        return abra[0];
    }
    return '\0';
}

func main(): int {
    array<char, 5> word = {'H', 'e', 'l', 'l', 'o'};
    char c = pick(word, true);
    print(c);
    print_endl();
    print(add(2, 3));
    print_endl();
    free(word);
    return 0;
}

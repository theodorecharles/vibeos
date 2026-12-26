int square(int n) {
    return n * n;
}

int main(void) {
    int sum = 0;
    for (int i = 1; i <= 5; i++) {
        sum += square(i);
    }
    printf("Sum of squares = %d\n", sum);
    printf("ELF magic = %x\n", read_byte("/bin/cc", 0));
    return 0;
}

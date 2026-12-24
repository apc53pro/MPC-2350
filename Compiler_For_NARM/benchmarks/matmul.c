volatile int seed = 3;
int A[12][12];
int Bm[12][12];
int C[12][12];
void matmul(int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            int s = 0;
            for (int k = 0; k < n; k++) s += A[i][k] * Bm[k][j];
            C[i][j] = s;
        }
}
int main(void) {
    int v = seed;
    for (int i = 0; i < 12; i++)
        for (int j = 0; j < 12; j++) { v = (v * 17 + 5) % 101; A[i][j] = v - 50; Bm[j][i] = (v * 3) % 23 - 11; }
    matmul(12);
    int check = 0;
    for (int i = 0; i < 12; i++)
        for (int j = 0; j < 12; j++) check = check * 7 + C[i][j];
    return check & 0x7fffffff;
}

volatile unsigned seed = 4242;
int arr[300];
void quicksort(int *a, int lo, int hi) {
    while (lo < hi) {
        int pivot = a[(lo + hi) >> 1];
        int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < pivot) i++;
            while (a[j] > pivot) j--;
            if (i <= j) { int t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
        }
        if (j - lo < hi - i) { quicksort(a, lo, j); lo = i; }
        else { quicksort(a, i, hi); hi = j; }
    }
}
int main(void) {
    unsigned x = seed;
    for (int i = 0; i < 300; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; arr[i] = (int)(x % 100000u); }
    quicksort(arr, 0, 299);
    int check = 0;
    for (int i = 1; i < 300; i++) { if (arr[i - 1] > arr[i]) return -1; check += arr[i] * i; }
    return check & 0x7fffffff;
}

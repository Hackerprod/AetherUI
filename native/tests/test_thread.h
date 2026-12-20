/* Pruebas: ejecutar una funcion en otro hilo y esperar a que termine, con
 * pthread en POSIX y _beginthreadex en Windows (MSVC no trae pthread.h). Lo
 * usan las pruebas que comprueban que una superficie rechaza llamadas desde un
 * hilo que no es el suyo. Devuelve 0 si el hilo se creo y termino. */
#ifndef AETHER_TEST_THREAD_H
#define AETHER_TEST_THREAD_H
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
typedef struct { void* (*fn)(void*); void* arg; } aether_test_thread_start;
static unsigned __stdcall aether_test_thread_entry(void* p) {
  aether_test_thread_start* s = (aether_test_thread_start*)p;
  s->fn(s->arg);
  return 0;
}
static int aether_test_run_in_thread(void* (*fn)(void*), void* arg) {
  aether_test_thread_start s = {fn, arg};
  HANDLE h = (HANDLE)_beginthreadex(NULL, 0, aether_test_thread_entry, &s, 0, NULL);
  if (!h) return 1;
  const DWORD w = WaitForSingleObject(h, INFINITE);
  CloseHandle(h);
  return w == WAIT_OBJECT_0 ? 0 : 1;
}
#else
#include <pthread.h>
static int aether_test_run_in_thread(void* (*fn)(void*), void* arg) {
  pthread_t t;
  if (pthread_create(&t, NULL, fn, arg)) return 1;
  return pthread_join(t, NULL) ? 1 : 0;
}
#endif
#endif

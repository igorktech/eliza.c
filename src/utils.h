#ifndef UTILS
#define UTILS

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARRAY_SIZE(x) (sizeof(x) / sizeof(x[0]))

#ifndef DEQUE_LIST_IMPL
// ----------------- STD-like Deque -----------------
#define DEQUE_CHUNK_SIZE 32
#define DEQUE_MAP_CAPACITY 8
typedef struct Deque {
    void ***map;
    size_t map_capacity;
    size_t allocated_chunks;

    size_t front_chunk;
    size_t front_pos;

    size_t back_chunk;
    size_t back_pos; // next empty element after inserted

    size_t size;
} Deque;
#else

// ----------------- Deque List -----------------
typedef struct Node {
    void *data;
    struct Node *prev;
    struct Node *next;
} Node;

typedef struct Deque {
    Node *front;
    Node *back;
    size_t size;
} Deque;

#endif
Deque *deque_create(void);
void deque_clear(Deque *dq, void (*free_func)(void *));
void deque_destroy(Deque *dq, void (*free_func)(void *));

int deque_is_empty(Deque *dq);
size_t deque_size(Deque *dq);

int deque_insert(Deque *dq, size_t index, void *element);
void *deque_erase(Deque *dq, size_t index);

void *deque_at(Deque *dq, size_t index);
void *deque_front(Deque *dq);
void *deque_back(Deque *dq);

int deque_push_front(Deque *dq, void *element);
void *deque_pop_front(Deque *dq);
int deque_push_back(Deque *dq, void *element);
void *deque_pop_back(Deque *dq);

typedef struct Stack {
    Deque *dq;
} Stack;

Stack *stack_create(void);
void stack_destroy(Stack *s, void (*free_func)(void *));
int stack_is_empty(Stack *s);
size_t stack_size(Stack *q);
void *stack_top(Stack *s);
int stack_push(Stack *s, void *element);
void *stack_pop(Stack *s);

typedef struct Queue {
    Deque *dq;
} Queue;

Queue *queue_create(void);
void queue_destroy(Queue *q, void (*free_func)(void *));
int queue_is_empty(Queue *q);
size_t queue_size(Queue *q);
void *queue_front(Queue *q);
int queue_push(Queue *q, void *element);
void *queue_pop(Queue *q);

// ----------------- Hash table -----------------
typedef struct pair {
    char *key;
    void *value;
    struct pair *next;
} Pair;

typedef struct htable {
    size_t size, capacity;
    struct pair **tab;
    uint32_t (*hash)(const char *);
} HashTable;

/*
 * hash(htable, data):
 * compute the hash of the nul terminated string data.
 */
uint32_t default_hash(const char *data);

/*
 * create_htable(capacity):
 * build a new hash table with initial capacity.
 */
HashTable *hash_table_create(size_t capacity);

/*
 * destroy_htable(htable):
 * delete the hash table and all its pairs.
 */
void hash_table_destroy(HashTable *htable, void (*free_func)(void *));
/*
 * access_htable(htable, key):
 * returns a pointer to the pair containing the given key
 * returns NULL if the key is not present
 */
Pair *hash_table_get(HashTable *htable, char *key);

/*
 * add_htable(htable,key,value):
 * add the pair (key,value) to the hash table
 */
int hash_table_add(HashTable *htable, char *key, void *value,
                   void (*free_func)(void *));

/*
 * hash_table_resize(htable, new_capacity):
 * rehash every pair into a table of the given capacity. Returns 0 on success.
 */
int hash_table_resize(HashTable *htable, size_t new_capacity);

/*
 * remove_htable(htable, key):
 * removes the pair containing the given key from the hash table
 */
void *hash_table_remove(HashTable *htable, char *key);

/*
 * clear_htable(htable):
 * delete all pairs in the table
 */
void hash_table_clear(HashTable *htable, void (*free_func)(void *));

// ----------------- Vector ---------------------
typedef struct Vector {
    void **items;
    size_t count;
    size_t capacity;
} Vector;

/*
 * vector_create(initial_capacity):
 * create a new vector with the given initial capacity.
 * returns a pointer to the new vector, or NULL on failure (e.g. OOM).
 */
Vector *vector_create(size_t initial_capacity);

/*
 * vector_push(v, item):
 * add item to the end of the vector, resizing if necessary.
 * returns true on success, false on failure (e.g. OOM).
 */
bool vector_push(Vector *v, void *item);

/*
 * vector_clear(v, free_elem):
 * clear the vector and optionally free its elements using free_elem callback.
 * After this call, the vector is empty but still allocated and can be reused.
 */
void vector_clear(Vector *v, void (*free_elem)(void *));

/*
 * vector_destroy(v, free_elem):
 * clear the vector (freeing elements if free_elem is provided) and free the
 * vector itself. After this call, the vector pointer should not be used.
 */
void vector_destroy(Vector *v, void (*free_elem)(void *));

// ----------------- String utils -----------------

Vector *tokenize_string(const char *str, const char *delim);
// ----------------- File utils -----------------
char *read_file(const char *file_path);
#endif // UTILS

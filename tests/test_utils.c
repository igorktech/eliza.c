#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Person {
    char name[50];
    int age;
} Person;

/* Функция для освобождения памяти Person */
void free_person(void *data) {
    free(data);
}
int main() {
    /* ---------- DEQUE EXAMPLE ---------- */
    // Create Deque
    printf("Trying to create Deque\n");
    Deque *dq = deque_create();

    printf("Malloc Person\n");
    Person *p1 = malloc(sizeof(Person));
    if (!p1) {
        fprintf(stderr, "Failed to initialize memory for Person.\n");
        deque_destroy(dq, free_person);
        exit(EXIT_FAILURE);
    }
    printf("Add person to the end\n");
    strcpy(p1->name, "Alice");
    p1->age = 30;
    if (deque_push_back(dq, p1) != 0) {
        fprintf(stderr, "Не удалось добавить Person в конец.\n");
        free(p1);
        deque_destroy(dq, free_person);
        exit(EXIT_FAILURE);
    }
    printf("Push Back: %s, %d\n", p1->name, p1->age);

    // Добавляем Person в начало
    Person *p2 = malloc(sizeof(Person));
    if (!p2) {
        fprintf(stderr, "Не удалось выделить память для Person.\n");
        deque_destroy(dq, free_person);
        exit(EXIT_FAILURE);
    }
    strcpy(p2->name, "Bob");
    p2->age = 25;
    if (deque_push_front(dq, p2) != 0) {
        fprintf(stderr, "Не удалось добавить Person в начало.\n");
        free(p2);
        deque_destroy(dq, free_person);
        exit(EXIT_FAILURE);
    }
    printf("Push Front: %s, %d\n", p2->name, p2->age);

    // Добавляем ещё одного Person в конец
    for (int i = 0; i < 10; i++) {
        Person *p = malloc(sizeof(Person));
        if (!p) {
            fprintf(stderr, "Не удалось выделить память для Person.\n");
            deque_destroy(dq, free_person);
            exit(EXIT_FAILURE);
        }
        sprintf(p->name, "Person %d", i);
        p->age = 20 + i;
        if (deque_push_back(dq, p) != 0) {
            fprintf(stderr, "Не удалось добавить Person в конец.\n");
            free(p);
            deque_destroy(dq, free_person);
            exit(EXIT_FAILURE);
        }
        printf("Push Back: %s, %d\n", p->name, p->age);
    }
    Person *p3 = malloc(sizeof(Person));
    if (!p3) {
        fprintf(stderr, "Не удалось выделить память для Person.\n");
        deque_destroy(dq, free_person);
        exit(EXIT_FAILURE);
    }
    strcpy(p3->name, "Charlie");
    p3->age = 35;
    if (deque_push_back(dq, p3) != 0) {
        fprintf(stderr, "Не удалось добавить Person в конец.\n");
        free(p3);
        deque_destroy(dq, free_person);
        exit(EXIT_FAILURE);
    }
    printf("Push Back: %s, %d\n", p3->name, p3->age);

    // Получаем и выводим front и back элементы
    Person *front = (Person *)deque_front(dq);
    Person *back = (Person *)deque_back(dq);
    if (front && back) {
        printf("\nFront Element: %s, %d\n", front->name, front->age);
        printf("Back Element: %s, %d\n", back->name, back->age);
    }

    // Удаляем элемент из конца
    Person *popped_back = (Person *)deque_pop_back(dq);
    if (popped_back) {
        printf("\nPop Back: %s, %d\n", popped_back->name, popped_back->age);
        free(popped_back);
    }

    // Удаляем элемент из начала
    Person *popped_front = (Person *)deque_pop_front(dq);
    if (popped_front) {
        printf("Pop Front: %s, %d\n", popped_front->name, popped_front->age);
        free(popped_front);
    }

    // Очищаем Deque
    deque_clear(dq, free_person);

    // Уничтожаем Deque
    deque_destroy(dq, NULL); // NULL, так как элементы уже освобождены

    /* ---------- QUEUE EXAMPLE ---------- */
    Queue *q = queue_create();
    queue_push(q, "Hello");
    queue_push(q, "World");

    printf("Front of queue: %s\n", (char *)queue_front(q));
    printf("Dequeued: %s\n", (char *)queue_pop(q));
    printf("Dequeued: %s\n", (char *)queue_pop(q));
    queue_destroy(q, NULL);

    /* ---------- STACK EXAMPLE ---------- */
    Stack *s = stack_create();
    stack_push(s, "Alpha");
    stack_push(s, "Beta");

    printf("Stack top: %s\n", (char *)stack_top(s));
    printf("Popped: %s\n", (char *)stack_pop(s));
    printf("Popped: %s\n", (char *)stack_pop(s));
    printf("Stack is empty: %s\n", stack_is_empty(s) ? "true" : "false");
    stack_destroy(s, NULL);

    /* ---------- DEQUE LIST EXAMPLE ---------- */

    /* ---------- HASH TABLE EXAMPLE ---------- */

    HashTable *ht_with_strdup = hash_table_create(2);

    printf("\nExample with strdup:\n");
    // Insert key-value pairs using strdup for dynamically allocated strings
    hash_table_add(ht_with_strdup, "key1", strdup("value1"), free);
    hash_table_add(ht_with_strdup, "key2", strdup("value2"), free);
    hash_table_add(ht_with_strdup, "key3", strdup("value3"), free);

    // Retrieve and print values
    Pair *p = hash_table_get(ht_with_strdup, "key1");
    if (p) {
        printf("Value for key1: %s\n", (char *)p->value);
    }

    p = hash_table_get(ht_with_strdup, "key2");
    if (p) {
        printf("Value for key2: %s\n", (char *)p->value);
    }

    p = hash_table_get(ht_with_strdup, "key3");
    if (p) {
        printf("Value for key3: %s\n", (char *)p->value);
    }

    // Remove a key and free its returned value
    void *removed_value = hash_table_remove(ht_with_strdup, "key2");
    if (removed_value) {
        printf("Removed value for key2: %s\n", (char *)removed_value);
        free(removed_value); // We must free it here since we own it now
    }

    // Clear the hash table and destroy it
    printf("\nClearing and destroying hash table (ht_with_strdup)\n");
    hash_table_clear(ht_with_strdup, free);
    printf("Cleared\n");
    hash_table_destroy(ht_with_strdup, free);

    // -------------------------------------------------------------
    // Example 2: Without strdup (string literals)
    // -------------------------------------------------------------
    printf("\nExample without strdup:\n");
    HashTable *ht_without_strdup = hash_table_create(2);

    // Insert key-value pairs, all static (literal) strings
    // We pass NULL for free_func here, because we do NOT want
    // to free any static strings.
    hash_table_add(ht_without_strdup, "key1", "value1", NULL);
    hash_table_add(ht_without_strdup, "key2", "value2", NULL);
    hash_table_add(ht_without_strdup, "key3", "value3", NULL);

    // Retrieve and print values
    p = hash_table_get(ht_without_strdup, "key1");
    if (p) {
        printf("Value for key1: %s\n", (char *)p->value);
    }

    p = hash_table_get(ht_without_strdup, "key2");
    if (p) {
        printf("Value for key2: %s\n", (char *)p->value);
    }

    p = hash_table_get(ht_without_strdup, "key3");
    if (p) {
        printf("Value for key3: %s\n", (char *)p->value);
    }

    // Remove a key
    removed_value = hash_table_remove(ht_without_strdup, "key2");
    if (removed_value) {
        // This is "value2", which was static. We do NOT free it.
        printf("Removed value for key2: %s\n", (char *)removed_value);
    }

    // Clear and destroy
    // Again, pass NULL because we never dynamically allocated these values
    hash_table_clear(ht_without_strdup, NULL);
    hash_table_destroy(ht_without_strdup, NULL);
    return 0;
}

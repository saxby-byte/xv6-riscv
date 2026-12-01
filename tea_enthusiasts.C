#define _DEFAULT_SOURCE

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define SUPPLIER_COUNT 9
#define ENTHUSIAST_COUNT 18

#define RED   "\033[0;31m"
#define GREEN "\033[0;92m"
#define RESET "\033[0m"

typedef struct {
    const char *name;
    int pouches;
    int batch_size;
    bool stop;

    sem_t supplier_request;
    pthread_cond_t available;
    pthread_cond_t depleted;
    pthread_t thread;
} Ingredient;

typedef struct {
    int id;
    int recipe_count;
    unsigned int random_state;
} EnthusiastArgs;

static Ingredient ingredients[SUPPLIER_COUNT] = {
    {"black tea",       0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"green tea",       0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"bergamot oil",    0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"hibiscus leaves", 0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"puffed rice",     0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"spices",          0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"chamomile",       0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"peppermint oil",  0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
    {"dried berries",   0, 0, false, 0, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0}
};

static pthread_mutex_t inventory_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t output_mutex = PTHREAD_MUTEX_INITIALIZER;

static unsigned int next_random(unsigned int *state)
{
    unsigned int x = *state;

    if (x == 0U) {
        x = 0xA341316CU;
    }

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void print_message(const char *color, const char *message)
{
    pthread_mutex_lock(&output_mutex);
    printf("%s%s%s\n", color, message, RESET);
    fflush(stdout);
    pthread_mutex_unlock(&output_mutex);
}

static void wait_for_semaphore(sem_t *semaphore)
{
    while (sem_wait(semaphore) == -1 && errno == EINTR) {
        /* Retry if interrupted by a signal. */
    }
}

static void *supplier_thread(void *argument)
{
    Ingredient *ingredient = argument;

    pthread_mutex_lock(&inventory_mutex);
    ingredient->pouches += ingredient->batch_size;

    char message[160];
    (void)snprintf(message, sizeof(message),
                   "Supplier adds %d pouch(es) of %s. Available: %d.",
                   ingredient->batch_size, ingredient->name,
                   ingredient->pouches);
    print_message(RED, message);
    pthread_cond_broadcast(&ingredient->available);
    pthread_mutex_unlock(&inventory_mutex);

    for (;;) {
        wait_for_semaphore(&ingredient->supplier_request);

        pthread_mutex_lock(&inventory_mutex);

        /*
         * A supplier waits until its current supply is gone before adding
         * another batch. The condition-variable loop handles spurious wakes.
         */
        while (ingredient->pouches > 0 && !ingredient->stop) {
            pthread_cond_wait(&ingredient->depleted, &inventory_mutex);
        }

        if (ingredient->stop) {
            pthread_mutex_unlock(&inventory_mutex);
            break;
        }

        ingredient->pouches += ingredient->batch_size;

        (void)snprintf(message, sizeof(message),
                       "Supplier adds %d pouch(es) of %s. Available: %d.",
                       ingredient->batch_size, ingredient->name,
                       ingredient->pouches);
        print_message(RED, message);
        pthread_cond_broadcast(&ingredient->available);
        pthread_mutex_unlock(&inventory_mutex);
    }

    return NULL;
}

static void procure_ingredient(Ingredient *ingredient, int enthusiast_id)
{
    pthread_mutex_lock(&inventory_mutex);

    while (ingredient->pouches == 0) {
        char message[160];

        (void)snprintf(message, sizeof(message),
                       "Enthusiast %d is waiting for %s.",
                       enthusiast_id, ingredient->name);
        print_message(GREEN, message);

        /* Wake the specific supplier, then wait for its replenishment. */
        (void)sem_post(&ingredient->supplier_request);
        pthread_cond_wait(&ingredient->available, &inventory_mutex);
    }

    ingredient->pouches--;

    if (ingredient->pouches == 0) {
        pthread_cond_signal(&ingredient->depleted);
    }

    pthread_mutex_unlock(&inventory_mutex);
}

static void *enthusiast_thread(void *argument)
{
    EnthusiastArgs *args = argument;
    int recipes_tried = 0;

    for (int recipe = 0; recipe < args->recipe_count; recipe++) {
        bool selected[SUPPLIER_COUNT] = {false};
        char message[512];
        size_t used = 0;

        /* Select one or two tea varieties: black, green, or both. */
        selected[0] = (next_random(&args->random_state) % 2U) != 0U;
        selected[1] = (next_random(&args->random_state) % 2U) != 0U;

        if (!selected[0] && !selected[1]) {
            selected[next_random(&args->random_state) % 2U] = true;
        }

        /* Select between one and four of the specified non-tea ingredients. */
        int add_in_count =
            1 + (int)(next_random(&args->random_state) % 4U);

        for (int selected_count = 0; selected_count < add_in_count;) {
            int index = 2 + (int)(next_random(&args->random_state) % 4U);

            if (!selected[index]) {
                selected[index] = true;
                selected_count++;
            }
        }

        used = (size_t)snprintf(message, sizeof(message),
                                "Enthusiast %d recipe %d:",
                                args->id, recipe + 1);

        for (int i = 0; i < 6; i++) {
            if (selected[i] && used < sizeof(message)) {
                int written = snprintf(message + used, sizeof(message) - used,
                                       " %s;", ingredients[i].name);
                if (written > 0) {
                    used += (size_t)written;
                }
            }
        }

        print_message(GREEN, message);

        for (int i = 0; i < 6; i++) {
            if (selected[i]) {
                procure_ingredient(&ingredients[i], args->id);
            }
        }

        (void)snprintf(message, sizeof(message),
                       "Enthusiast %d has prepared the tea.",
                       args->id);
        print_message(GREEN, message);

        recipes_tried++;

        /* Drink/rest for a random interval, as specified. */
        (void)usleep((useconds_t)(next_random(&args->random_state) % 5000U));
    }

    (void)snprintf(message, sizeof(message),
                   "Enthusiast %d finished after trying %d recipe(s).",
                   args->id, recipes_tried);
    print_message(GREEN, message);

    return NULL;
}

int main(void)
{
    pthread_t enthusiasts[ENTHUSIAST_COUNT];
    EnthusiastArgs enthusiast_args[ENTHUSIAST_COUNT];
    unsigned int seed = (unsigned int)time(NULL);

    printf("CS 370 Project 5 - Tea Enthusiast Problem - Solved by <your name>\n");

    for (int i = 0; i < SUPPLIER_COUNT; i++) {
        ingredients[i].batch_size = 1 + (int)(rand_r(&seed) % 10U);

        if (sem_init(&ingredients[i].supplier_request, 0, 0) != 0) {
            perror("sem_init");
            return EXIT_FAILURE;
        }

        if (pthread_create(&ingredients[i].thread, NULL,
                           supplier_thread, &ingredients[i]) != 0) {
            perror("pthread_create supplier");
            return EXIT_FAILURE;
        }
    }

    for (int i = 0; i < ENTHUSIAST_COUNT; i++) {
        enthusiast_args[i].id = i + 1;
        enthusiast_args[i].recipe_count =
            15 + (int)(rand_r(&seed) % 11U);
        enthusiast_args[i].random_state =
            rand_r(&seed) ^ (unsigned int)(i + 1);

        if (pthread_create(&enthusiasts[i], NULL,
                           enthusiast_thread, &enthusiast_args[i]) != 0) {
            perror("pthread_create enthusiast");
            return EXIT_FAILURE;
        }
    }

    for (int i = 0; i < ENTHUSIAST_COUNT; i++) {
        pthread_join(enthusiasts[i], NULL);
    }

    /* Stop suppliers after all enthusiasts have finished. */
    pthread_mutex_lock(&inventory_mutex);
    for (int i = 0; i < SUPPLIER_COUNT; i++) {
        ingredients[i].stop = true;
        (void)sem_post(&ingredients[i].supplier_request);
        pthread_cond_broadcast(&ingredients[i].depleted);
    }
    pthread_mutex_unlock(&inventory_mutex);

    for (int i = 0; i < SUPPLIER_COUNT; i++) {
        pthread_join(ingredients[i].thread, NULL);
        (void)sem_destroy(&ingredients[i].supplier_request);
        (void)pthread_cond_destroy(&ingredients[i].available);
        (void)pthread_cond_destroy(&ingredients[i].depleted);
    }

    (void)pthread_mutex_destroy(&inventory_mutex);
    (void)pthread_mutex_destroy(&output_mutex);

    return EXIT_SUCCESS;
}

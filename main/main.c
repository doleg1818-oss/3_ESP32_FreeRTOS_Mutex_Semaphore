#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>

#include "esp_mesh.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "esp_log.h"
#include "portmacro.h"
#include "inttypes.h" 

#include "esp_system.h"
#include "string.h"
#include "sdkconfig.h"
#include "esp_cpu.h"

#include "freertos/semphr.h"


#define WORKER_TASK_STACK_SIZE		2048
#define WORKER_TASK_PRIORITY		5

#define CONTROLLER_TASK_STACK_SIZE	3072
#define CONTROLLER_TASK_PRIORITY	8

#define WORKER_TEST_CORE			1
#define CONTROLLER_TEST_CORE		0

#define INCREMENTS_PER_TASK			20000U
#define WORKER_TASK_COUNT			2

static const char *TAG = "RACE_CONNECTION";

static TaskHandle_t controller_task_handle = NULL;
static TaskHandle_t worker_a_task_handle = NULL;
static TaskHandle_t worker_b_task_handle = NULL;
 
static volatile uint32_t shared_counter = 0;

static SemaphoreHandle_t shared_counter_mutex = NULL;

#define USE_SHARED_COUNTER_MUTEX 1


static void race_worker_task(void *paremeters)
{
	const char *TAG = "WORKER TASK";
	
	const char *task_name = pcTaskGetName(NULL);
	
	ESP_LOGI(TAG, "%s created and waiting for start", task_name);
	
	// waiting command from controller race_condition_task
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	ESP_LOGI(TAG, "%s task started", task_name);
	
	for(uint32_t i = 0; i < INCREMENTS_PER_TASK; i++)
	{
#if USE_SHARED_COUNTER_MUTEX
		BaseType_t mutex_status = xSemaphoreTake(shared_counter_mutex, portMAX_DELAY);
		if(mutex_status != pdTRUE)
		{
			ESP_LOGI(TAG, "%s failed to take mutex", task_name);
			continue;
		}
		
#endif	
		uint32_t local_value = shared_counter;
		// Let sheduler switch to another task (make "rase condition")
		taskYIELD();
		shared_counter = local_value+ 1U;
		
#if USE_SHARED_COUNTER_MUTEX
		BaseType_t give_status = xSemaphoreGive(shared_counter_mutex);		
		if(give_status != pdTRUE)
		{
			ESP_LOGI(TAG, "%s failed to give mutex", task_name);
		}
#endif	
	}
	ESP_LOGI(TAG, "%s task finished", task_name);
	
	// Notify to controller_task
	xTaskNotifyGive(controller_task_handle);
	vTaskDelete(NULL);
}

static void race_condition_task(void *paremeters)
{
	const char *TAG = "WORKER TASK";
	
	BaseType_t status;
	shared_counter = 0;
	
	ESP_LOGI(TAG, "Create working tasks");
	
	
	// two task works on the same COre and have same priority
	status = xTaskCreatePinnedToCore(race_worker_task, "worker_a_task",WORKER_TASK_STACK_SIZE, NULL, WORKER_TASK_PRIORITY, &worker_a_task_handle, WORKER_TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGI(TAG, "Failed to create worker_a_task");
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	status = xTaskCreatePinnedToCore(race_worker_task, "worker_b_task",WORKER_TASK_STACK_SIZE, NULL, WORKER_TASK_PRIORITY, &worker_b_task_handle, WORKER_TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGI(TAG, "Failed to create worker_b_task");
		
		vTaskDelete(worker_a_task_handle);
		worker_a_task_handle = NULL;
		controller_task_handle = NULL;
		
		vTaskDelete(NULL);
	}
	
	// Run command for two tasks worker_a_task and worker_b_task
	xTaskNotifyGive(worker_a_task_handle);
	xTaskNotifyGive(worker_b_task_handle);
	
	// Waiting until worker_a_task_handle and worker_b_task_handle finish their work
	uint32_t completed_workers = 0;
	
	while(completed_workers < WORKER_TASK_COUNT)
	{
		completed_workers += ulTaskNotifyTake(pdTRUE, portMAX_DELAY);		// count to 2 beacouse are two tasks worker_a_task and worker_b_task
	}
	
	const uint32_t expectet_count =  INCREMENTS_PER_TASK * WORKER_TASK_COUNT;
	const uint32_t actual_count = shared_counter;
	const uint32_t lost_count = expectet_count - actual_count;
	
	ESP_LOGI(TAG, "Test finiched");
	
	ESP_LOGI(TAG, "expectet_count:=%" PRIu32
	 " actual_count=%" PRIu32
	 " lost_count=%" PRIu32,
	 expectet_count, 
	 actual_count, 
	 lost_count);
	
	worker_a_task_handle = NULL;
	worker_b_task_handle = NULL;
	
#if USE_SHARED_COUNTER_MUTEX
	vSemaphoreDelete(shared_counter_mutex);
	shared_counter_mutex = NULL;
#endif	
	
	controller_task_handle = NULL;
	
	vTaskDelete(NULL);	
}


void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");
	
#if USE_SHARED_COUNTER_MUTEX
	shared_counter_mutex = xSemaphoreCreateMutex();
	if(shared_counter_mutex == NULL)
	{
		ESP_LOGE(TAG, "Failed to create shared_counter_mutex");
		return;
	}
	ESP_LOGI(TAG, "shared_counter_mutex was create successfully");

#endif	
	
	BaseType_t status = xTaskCreatePinnedToCore(race_condition_task, "race_condition_task",CONTROLLER_TASK_STACK_SIZE, NULL, CONTROLLER_TASK_PRIORITY, &controller_task_handle, CONTROLLER_TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGI(TAG, "Failed to create race_condition_task");
		
		vSemaphoreDelete(shared_counter_mutex);
		shared_counter_mutex = NULL;
		return;
	}



	ESP_LOGI(TAG, "Tasks and queue create susesfuly");	
}




























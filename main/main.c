#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>

#include "esp_mesh.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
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

#define USE_MUTEX_PRIORITY_INHERIATNCE 		1
	
#define LOW_TASK_SIZE						2048 	
#define LOW_TASK_PRIORITY					2

#define MEDIUM_TASK_SIZE					2048 	
#define MEDIUM_TASK_PRIORITY				4

#define HIGH_TASK_SIZE						2048
#define HIGH_TASK_PRIORITY					6 	

#define CONTROLLER_TASK_SIZE				3072
#define CONTROLLER_TASK_PRIORITY			8 

#define TEST_CORE							1

static const uint32_t LOW_WORK_TIME_MS = 1000U;
static const uint32_t MEDIUM_WORK_TIME_MS = 2000U;
static const uint32_t HIGH_WAIT_TIME_MS = 5000U;
				
// Actions bites
#define LOW_RESOURCE_ACQUIRED_BIT		(1UL << 0)
#define LOW_FINISHED_BIT				(1UL << 1)
#define MEDIUM_FINISHED_BIT				(1UL << 2)
#define HIGH_FINISHED_BIT				(1UL << 3)
#define ALL_FINISHED_BITS (LOW_FINISHED_BIT | MEDIUM_FINISHED_BIT | HIGH_FINISHED_BIT)

static const char *TAG = "PRIORITY_INVERSION";


static SemaphoreHandle_t resource_lock = NULL;

static TaskHandle_t controller_task_handle = NULL;
static TaskHandle_t high_task_handle = NULL;
static TaskHandle_t medium_task_handle = NULL;
static TaskHandle_t low_task_handle = NULL;

// volatile need for compilator can't optimize this variable and always work with it
static volatile  uint32_t work_sink = 0;

static uint32_t tick_to_ms(TickType_t ticks)
{
	return(uint32_t)((uint64_t)ticks * 1000ULL)/ configTICK_RATE_HZ;
}

static void busy_work_ms(uint32_t duration_ms)
{
	TickType_t start_ticks = xTaskGetTickCount();
	TickType_t duration_ticks = pdMS_TO_TICKS(duration_ms);
	
	while((xTaskGetTickCount() - start_ticks) < duration_ticks)
	{
		work_sink++;
	}
}

static void low_proirity_task(void *parameters)
{
	static const char *TAG = "LOW_TASK";
	
	ESP_LOGI(TAG, "Created, base priority=%u", (unsigned)LOW_TASK_PRIORITY);
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	ESP_LOGI(TAG, "Started");
	
	BaseType_t status = xSemaphoreTake(resource_lock, portMAX_DELAY);
	if(status != pdTRUE)                    								                           // ПРи які умові може це статися?
	{
		ESP_LOGE(TAG, "Failed to rake resource_lock");
		vTaskDelete(NULL);
	}
	ESP_LOGI(TAG, "resource_lock acquired, current priority = %u", (unsigned)uxTaskPriorityGet(NULL));
	//  Notify priority_inversion_controller_task that low_proirity_task takes resource_lock mutex
	xTaskNotify(controller_task_handle, LOW_RESOURCE_ACQUIRED_BIT, eSetBits);
	
	// After notify run medium_priority_task and high_priority_task
	// If resource_lock are MUTEX the low_proirity_task priority change form LOW to HIGH                   		    // HOW ???
	ESP_LOGI(TAG, "Starting protected work for %" PRIu32 " ms", LOW_WORK_TIME_MS);
	
	busy_work_ms(LOW_WORK_TIME_MS);
	
	ESP_LOGI(TAG,"Protected work finished, current priority =%u",  (unsigned)uxTaskPriorityGet(NULL));
	ESP_LOGI(TAG, "giving resource");
	
	status = xSemaphoreGive(resource_lock);
	if(status != pdTRUE)
	{
		ESP_LOGE(TAG, "Failet to give resource_lock mutex");
	}
	// After give resource_lock prioritet of low_proirity_task has return to previous prioritet.
	ESP_LOGI(TAG, "Resourse reliased, current priority =%u", (unsigned) uxTaskPriorityGet(NULL));
	xTaskNotify(controller_task_handle, LOW_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
}
static void medium_priority_task(void *parameters)
{
	static const char *TAG = "MEDIUM TASK";
	ESP_LOGI(TAG, "task started");
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	ESP_LOGI(TAG, "Started CPU work for %" PRIu32 "ms", MEDIUM_WORK_TIME_MS);
	
	// medium_priority_task doen't use resource_lock it only use CPU
	
	busy_work_ms(MEDIUM_WORK_TIME_MS);
	ESP_LOGI(TAG, "CPU work finished");
	
	xTaskNotify(controller_task_handle, MEDIUM_FINISHED_BIT, eSetBits);
	
	vTaskDelete(NULL);
}
static void high_priority_task(void *parameters)
{
	static const char *TAG = "HIGH PRIORITY TASK";
	ESP_LOGI(TAG, "high_priority_task created, priority=%u", (unsigned)HIGH_TASK_PRIORITY);
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // White notify from priority_inversion_controller_task
	
	ESP_LOGI(TAG, "Strated to trying to take resource");
	
	TickType_t start_ticks = xTaskGetTickCount();
	
	BaseType_t status = xSemaphoreTake(resource_lock, pdMS_TO_TICKS(HIGH_WAIT_TIME_MS));
	TickType_t elapsed_ticks = xTaskGetTickCount() - start_ticks;
	uint32_t elapse_ms = tick_to_ms(elapsed_ticks);
	
	if(status == pdTRUE)
	{
		ESP_LOGI(TAG, "resource_lock was acquired after %" PRIu32 "ms", elapse_ms);
		ESP_LOGI(TAG, "Executing high priority operation");
		
		status = xSemaphoreGive(resource_lock);
		if(status != pdTRUE)
		{
			ESP_LOGE(TAG, "Failed to tive resource");
		}
		else 
		{
			ESP_LOGI(TAG, "Resource resource");
		}
	}
	else 
	{
		ESP_LOGI(TAG, "Timeout after %" PRIu32 " ms", elapse_ms);
	}
	xTaskNotify(controller_task_handle, HIGH_FINISHED_BIT, eSetBits);	
	vTaskDelete(NULL);
}

static void priority_inversion_controller_task(void * parameters)
{
	static const char *TAG = "PRIORITY INVERSION TASK";
	 
#if USE_MUTEX_PRIORITY_INHERIATNCE
	 // Mutex has priority inheritance !!!!
	 resource_lock = xSemaphoreCreateMutex();
	 ESP_LOGI(TAG, "Using mutex with priority inheritance");
	 
#else
	// Binary semaphore dosn't have priority inheritance !!!!!
	resource_lock = xSemaphoreCreateBinary();
	if(resource_lock != NULL)
	{
		// After creating binary semaphore is empty, make it available
		xSemaphoreGive(resource_lock);
	}
	ESP_LOGI(TAG, "Using BINARY SEMAPHORE without prioriti inheritance");
#endif
	
	if(resource_lock == NULL)
	{
		ESP_LOGI(TAG, "Failed to create resource_lock semaphore");
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}

	BaseType_t status = xTaskCreatePinnedToCore(low_proirity_task, "low_proirity_task", LOW_TASK_SIZE, NULL, LOW_TASK_PRIORITY, &low_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create low_proirity_task");
		
		vSemaphoreDelete(resource_lock);
		resource_lock = NULL;
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	status = xTaskCreatePinnedToCore(medium_priority_task, "medium_priority_task", MEDIUM_TASK_SIZE, NULL, MEDIUM_TASK_PRIORITY, &medium_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create medium_priority_task");
		
		vSemaphoreDelete(resource_lock);
		resource_lock = NULL;
		
		vTaskDelete(low_task_handle);
		low_task_handle = NULL;
		
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	status = xTaskCreatePinnedToCore(high_priority_task, "high_priority_task", HIGH_TASK_SIZE, NULL, HIGH_TASK_PRIORITY, &high_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create high_priority_task");
		
		vSemaphoreDelete(resource_lock);
		resource_lock = NULL;
		
		vTaskDelete(low_task_handle);
		low_task_handle = NULL;
		
		vTaskDelete(medium_task_handle);
		medium_task_handle = NULL;
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	// First to all run low priority task: low_proirity_task
	ESP_LOGI(TAG, "Starting LOW task");
	xTaskNotifyGive(low_task_handle);
	
	// Waiting confirmation that low_proirity_task took resource_lock
	uint32_t notification_bits = 0;
	BaseType_t notify_status = xTaskNotifyWait(0, LOW_RESOURCE_ACQUIRED_BIT, &notification_bits, portMAX_DELAY);
	if((notify_status != pdTRUE) || (notification_bits & LOW_RESOURCE_ACQUIRED_BIT) == 0)
	{
		ESP_LOGE(TAG, "low_proirity_task didn't report resource acquisition");
	}
	
	// RUN medium_priority_task and high_priority_task
	ESP_LOGI(TAG, "RUN medium_priority_task and high_priority_task");
	xTaskNotifyGive(medium_task_handle);
	xTaskNotifyGive(high_task_handle);
	
	// Wait finich all there tasks
	uint32_t finished_bits = 0;
	while((finished_bits & ALL_FINISHED_BITS) != ALL_FINISHED_BITS)
	{
		uint32_t received_bits = 0;
		BaseType_t notyfy_status = xTaskNotifyWait(0, ALL_FINISHED_BITS, &received_bits, portMAX_DELAY);
		if(notyfy_status == pdTRUE)
		{
			finished_bits = finished_bits | received_bits;
			ESP_LOGI(TAG, "Finished bits: 0x%08" PRIX32, finished_bits);
		}
	}
	
	ESP_LOGI(TAG, "Priority inversion test finished");

	low_task_handle = NULL;
	medium_task_handle = NULL;
	high_task_handle = NULL;
	
	vSemaphoreDelete(resource_lock);
	resource_lock = NULL;
	
	controller_task_handle = NULL;
	vTaskDelete(NULL);	
}


void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");

	BaseType_t status = xTaskCreatePinnedToCore(priority_inversion_controller_task, "priority_inversion_controller_task", CONTROLLER_TASK_SIZE, NULL, CONTROLLER_TASK_PRIORITY, &controller_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create controller_task_priority");
	}
	
	ESP_LOGI(TAG, "Tasks and queue create successfully");	
}























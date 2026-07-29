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
#include "driver/gpio.h"

	
#define PRODUCER_TASK_SIZE					2048 	
#define PRODUCER_TASK_PRIORITY				5

#define CONSUMER_TASK_SIZE					2048 	
#define CONSUMER_TASK_PRIORITY				4

#define MONITOR_TASK_SIZE					2048 	
#define MONITOR_TASK_PRIORITY				3

#define CONTROLLER_TASK_SIZE				3072
#define CONTROLLER_TASK_PRIORITY			8 

#define TEST_CORE							1

#define BUTTON_GPIO							GPIO_NUM_4
				
// Worker task setd this bits
#define PRODUSER_ACTIVE_BIT				(1UL << 0)
#define CONSUMER_ACTIVE_BIT				(1UL << 1)
#define PRODUSER_DONE_BIT				(1UL << 2)
#define CONSUMER_DONE_BIT				(1UL << 3)
#define MONITOR_STOP_BIT				(1UL << 4)
#define ALL_FINISHED_BITS (PRODUSER_FINISHED_BIT | CONSUMER_FINISHED_BIT)

// Finish bits for controller task
#define PRODUSER_FINISHED_BIT			(1UL << 0)
#define CONSUMER_FINISHED_BIT			(1UL << 1)
#define MONITOR_FINISHED_BIT			(1UL << 2)

#define WORKERS_FINISHED_BITS			(PRODUSER_FINISHED_BIT | CONSUMER_FINISHED_BIT)

static const char *TAG = "RTOS MONITOR";

static SemaphoreHandle_t event_semaphore = NULL;

static TaskHandle_t produser_task_handle = NULL;
static TaskHandle_t consumer_task_handle = NULL;
static TaskHandle_t controller_task_handle = NULL;
static TaskHandle_t monitor_task_handle = NULL;

static const uint32_t TOTAL_EVENT_COUNT = 8U;
static const uint32_t SEMAPHORE_MAX_COUNT = 10U;
static const uint32_t SEAMPHORE_INITIAL_COUNT = 0;
static const uint32_t PRODUSER_PERIOD_MS = 350U;
static const uint32_t CASTOMER_PROCESSING_TIME_MS = 100U;
static const uint32_t MONITOR_PERIOD_MS = 			1000U;

static void produser_task(void * parameters)
{
	(void)parameters;
	static const char *TAG = "PRODUSER TASK";
	
	ESP_LOGI(TAG, "Created and waiting start");
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	
	ESP_LOGI(TAG, "Start");
	
	for(uint32_t event = 1; event <= TOTAL_EVENT_COUNT; event++)
	{
		// Imitation of event
		vTaskDelay(pdMS_TO_TICKS(PRODUSER_PERIOD_MS));
		ESP_LOGI(TAG, "Event%" PRIu32 " occurred", event);
		
		BaseType_t status = xSemaphoreGive(event_semaphore);
		if(status == pdTRUE)
		{
			ESP_LOGI(TAG, "Event %" PRIu32 " generated", event);
		}
		else 
		{
			// Counter semaphore reached max value 
			ESP_LOGE(TAG, "Semaphore is full, event %" PRIu32 " was not stoped" , event);
		}
		// Hartbeat   Say monitor task that producer was working
		xTaskNotify(monitor_task_handle, PRODUSER_ACTIVE_BIT, eSetBits);	
	}
	ESP_LOGI(TAG, "Finished");
	// Notify monitor task that producer is finished work
	xTaskNotify(monitor_task_handle, PRODUSER_DONE_BIT, eSetBits);	
	xTaskNotify(controller_task_handle, PRODUSER_FINISHED_BIT, eSetBits);
	vTaskSuspend(NULL);
}
	
static void consumer_task(void * parameters)
{
	(void)parameters;
	static const char *TAG = "CONSUMER TASK";

	ESP_LOGI(TAG, "Created and waiting start");
	
	for(uint32_t event = 1; event <= TOTAL_EVENT_COUNT; event++)
	{
		BaseType_t status = xSemaphoreTake(event_semaphore, portMAX_DELAY);
		if(status != pdTRUE)
		{
			ESP_LOGE(TAG, "Failed to take counting semaphore");
			break;
		}
		ESP_LOGI(TAG, "Prosessing event %" PRIu32 , event);
		
		vTaskDelay(pdMS_TO_TICKS(CASTOMER_PROCESSING_TIME_MS));
		
		ESP_LOGI(TAG, "Event %" PRIu32 " processed" , event);
		
		// Heartbeat  Say monitor task that consumer was working
		xTaskNotify(monitor_task_handle, CONSUMER_ACTIVE_BIT, eSetBits);	
	}
	
	ESP_LOGI(TAG, "Castomer finiched");
	xTaskNotify(monitor_task_handle, CONSUMER_DONE_BIT, eSetBits);	
	xTaskNotify(controller_task_handle, CONSUMER_FINISHED_BIT, eSetBits);	

	vTaskSuspend(NULL);
}
	
static void monitor_task(void *parameters)
{
	(void)parameters;
	static const char *TAG = "MONITOR";
	
	bool producer_finiched = false;
	bool consumer_finished = false;
	
	TickType_t last_wake_time = xTaskGetTickCount();
	
	ESP_LOGI(TAG, "Started, period=%" PRIu32 " ms", last_wake_time);
	
	for(;;)
	{
		// Accurecy peridicaly runs monitors
		vTaskDelayUntil(&last_wake_time, pdMS_TO_TICKS(MONITOR_PERIOD_MS));
		
		uint32_t notification_bits = 0;
		
		// Don't wait where, during vTaskDelayUntil working task save bits in notification value
		BaseType_t notify_status = xTaskNotifyWait(0, UINT32_MAX, &notification_bits, 0);
		if(notify_status != pdTRUE)
		{
			notification_bits = false;		
		}
		if((notification_bits & PRODUSER_DONE_BIT) != 0 )
		{
			producer_finiched = true;	
		}
		if((notification_bits & CONSUMER_DONE_BIT) != 0 )
		{
			consumer_finished = true;	
		}
		
		const char* producer_state;
		if(producer_finiched)
		{
			producer_state = "FINISHED";
		}
		else if((notification_bits & PRODUSER_ACTIVE_BIT) != 0) 
		{
			producer_state = "ACTIVE";
		}
		else 
		{
			producer_state = "MISSING";
		}
		const char* consumer_state;
		if(consumer_finished)
		{
			consumer_state = "FINISHED";
		}
		else if((notification_bits & CONSUMER_ACTIVE_BIT) != 0) 
		{
			consumer_state = "ACTIVE";
		}
		else 
		{
			consumer_state = "MISSING";
		}
		
		// Diagnostic information
		UBaseType_t pending_events = uxSemaphoreGetCount(event_semaphore);
		UBaseType_t produser_stack = uxTaskGetStackHighWaterMark(produser_task_handle);
		UBaseType_t consumer_stack = uxTaskGetStackHighWaterMark(consumer_task_handle);
		UBaseType_t monitor_stack = uxTaskGetStackHighWaterMark(NULL);
		uint32_t free_heap = esp_get_free_heap_size();
		uint32_t minimum_free_heap = esp_get_minimum_free_heap_size();
		
		ESP_LOGI(TAG, "Producer=%s, Castomer=%s, pending%u", producer_state, consumer_state, (unsigned)pending_events); 
		ESP_LOGI(TAG, "Stack watermark: producer=%u, consumer=%u, monitor=%u", (unsigned)produser_stack, (unsigned)consumer_stack, (unsigned)monitor_stack);
		ESP_LOGI(TAG, "Heap: free=%" PRIu32 " minimum-ever=%" PRIu32, free_heap, minimum_free_heap);
		
		// Controller say to monitor finich
		if((notification_bits & MONITOR_STOP_BIT) != 0)
		{
			ESP_LOGI(TAG, "Stop_requested");
			break;
		}
	}
	xTaskNotify(controller_task_handle, MONITOR_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
}


static void controller_task(void * parameters)
{
	(void)parameters;
	static const char *TAG = "CONTROLLER TASK";
	
	event_semaphore = xSemaphoreCreateCounting(SEMAPHORE_MAX_COUNT, SEAMPHORE_INITIAL_COUNT);
	if(event_semaphore == NULL)
	{
		ESP_LOGE(TAG, "Failed create event_semaphore");
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
		return;
	}
	
	BaseType_t status = xTaskCreatePinnedToCore(produser_task, "produser_task", PRODUCER_TASK_SIZE, NULL, PRODUCER_TASK_PRIORITY, &produser_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create produser_task");
		
		vSemaphoreDelete(event_semaphore);
		event_semaphore = NULL;
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	status = xTaskCreatePinnedToCore(consumer_task, "consumer_task", CONSUMER_TASK_SIZE, NULL, CONSUMER_TASK_PRIORITY, &consumer_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create consumer_task");
		
		vSemaphoreDelete(event_semaphore);
		event_semaphore = NULL;
		
		vTaskDelete(produser_task_handle);
		produser_task_handle = NULL;
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	status = xTaskCreatePinnedToCore(monitor_task, "monitor_task", MONITOR_TASK_SIZE, NULL, MONITOR_TASK_PRIORITY, &monitor_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create consumer_task");
		
		vSemaphoreDelete(event_semaphore);
		event_semaphore = NULL;
		
		vTaskDelete(produser_task_handle);
		produser_task_handle = NULL;
		
		vTaskDelete(consumer_task_handle);
		consumer_task_handle = NULL;
		
		controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	
	ESP_LOGI(TAG, "Starting producer");
	
	xTaskNotifyGive(produser_task_handle);
	
	// Waiting finich producer and consumer
	uint32_t finished_bits = 0;
	
	while((finished_bits & WORKERS_FINISHED_BITS) != WORKERS_FINISHED_BITS)
	{
		uint32_t received_bits =0;
		BaseType_t notify_status = xTaskNotifyWait(0, WORKERS_FINISHED_BITS, &received_bits, portMAX_DELAY);
		if(notify_status == pdTRUE)
		{
			finished_bits |= received_bits;
			ESP_LOGI(TAG, "Finished bits 0x%08" PRIX32, finished_bits);
		}

	} 
	ESP_LOGI(TAG, "Workers finished their work, stopping monitor");
	
	// Stop monitor task
	xTaskNotify(monitor_task_handle, MONITOR_STOP_BIT, eSetBits);
	// Receive confirmation that monitor task finish
	uint32_t monitor_bits = 0;
	do {
		uint32_t received_bits = 0;
		if(xTaskNotifyWait(0, MONITOR_FINISHED_BIT, &received_bits, portMAX_DELAY) == pdTRUE)
		{
			monitor_bits |= received_bits;
		}
	}while((monitor_bits & MONITOR_FINISHED_BIT) ==0);
	
	ESP_LOGI(TAG, "Monitor finished");
	
	// Delete all 
	vTaskDelete(produser_task_handle);
	vTaskDelete(consumer_task_handle);
	
	produser_task_handle = NULL;
	consumer_task_handle = NULL;
	monitor_task_handle = NULL;
		
	vSemaphoreDelete(event_semaphore);
	event_semaphore = NULL;
		
	vTaskDelete(NULL);
}

void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");

	
	BaseType_t status = xTaskCreatePinnedToCore(controller_task, "controller_task", CONTROLLER_TASK_SIZE, NULL, CONTROLLER_TASK_PRIORITY, &controller_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create controller_task");
	}
	
	ESP_LOGI(TAG, "Tasks controller_task created");	
}























#include "execfabric/task_queue.hpp"

#include <gtest/gtest.h>

namespace execfabric {

TEST(TaskQueueTest, OrdersPriorityAndKeepsFifoForTies) {
    TaskQueue queue;
    ASSERT_TRUE(queue.push({1, 2, "test", ""}));
    ASSERT_TRUE(queue.push({2, 5, "test", ""}));
    ASSERT_TRUE(queue.push({3, 5, "test", ""}));
    ASSERT_TRUE(queue.push({4, 1, "test", ""}));
    queue.close();

    EXPECT_EQ(queue.wait_pop()->id, 2);
    EXPECT_EQ(queue.wait_pop()->id, 3);
    EXPECT_EQ(queue.wait_pop()->id, 1);
    EXPECT_EQ(queue.wait_pop()->id, 4);
    EXPECT_FALSE(queue.wait_pop());
}

TEST(TaskQueueTest, RejectsPushAfterCloseAndDrainsExistingTasks) {
    TaskQueue queue;
    ASSERT_TRUE(queue.push({1, 0, "test", ""}));
    queue.close();
    EXPECT_FALSE(queue.push({2, 0, "test", ""}));
    EXPECT_EQ(queue.wait_pop()->id, 1);
    EXPECT_FALSE(queue.wait_pop());
}

}  // namespace execfabric

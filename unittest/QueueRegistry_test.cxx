/**
 * @file QueueRegistry_test.cxx QueueRegistry class Unit Tests
 *
 * This is part of the DUNE DAQ Application Framework, copyright 2020.
 * Licensing/copyright details are in the COPYING file that you should have
 * received with this code.
 */

#include "iomanager/queue/QueueRegistry.hpp"
#include "opmonlib/TestOpMonManager.hpp"

#include "conffwk/Configuration.hpp"

#define BOOST_TEST_MODULE QueueRegistry_test // NOLINT

#include "boost/test/unit_test.hpp"

#include <map>
#include <memory>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

BOOST_AUTO_TEST_SUITE(QueueRegistry_test)

using namespace dunedaq::iomanager;

struct ConfigurationFixture
{
  ConfigurationFixture()
  {
    confdb = std::make_shared<dunedaq::conffwk::Configuration>("oksconflibs:test/config/queueregistry_test.data.xml");
    confdb->get<dunedaq::confmodel::Queue>(queues);
  };
  static std::shared_ptr<dunedaq::conffwk::Configuration> confdb;
  static std::vector<const dunedaq::confmodel::Queue*> queues;
};
std::vector<const dunedaq::confmodel::Queue*> ConfigurationFixture::queues;
std::shared_ptr<dunedaq::conffwk::Configuration> ConfigurationFixture::confdb(nullptr);
BOOST_TEST_GLOBAL_FIXTURE(ConfigurationFixture);

BOOST_AUTO_TEST_CASE(Configure)
{
  dunedaq::opmonlib::TestOpMonManager opmgr;
  QueueRegistry::get().configure(ConfigurationFixture::queues, opmgr);

  BOOST_REQUIRE_EXCEPTION(QueueRegistry::get().configure(ConfigurationFixture::queues, opmgr),
                          QueueRegistryConfigured,
                          [&](QueueRegistryConfigured const&) { return true; });
}

BOOST_AUTO_TEST_CASE(CreateQueue)
{

  auto queue_ptr_deque = QueueRegistry::get().get_queue<int>("test_queue_stddeque");
  BOOST_REQUIRE(queue_ptr_deque != nullptr);
  auto queue_ptr_fspsc = QueueRegistry::get().get_queue<int>("test_queue_fspsc");
  BOOST_REQUIRE(queue_ptr_fspsc != nullptr);
  auto queue_ptr_fmpmc = QueueRegistry::get().get_queue<int>("test_queue_fmpmc");
  BOOST_REQUIRE(queue_ptr_fmpmc != nullptr);
  BOOST_REQUIRE_EXCEPTION(QueueRegistry::get().get_queue<int>("test_queue_unknown"),
                          QueueTypeUnknown,
                          [&](QueueTypeUnknown const&) { return true; });
}

BOOST_AUTO_TEST_CASE(ThreadSafeCreate)
{
  // The purpose of this test is to verify that multiple threads can call the
  // QueueRegistry get_queue() method at the same time for a queue that hasn't
  // been fully registered yet. The failure condition, as of December 2026, is
  // that an Unhandled 'opmonlib::NonUniqueNodeName' exception will be thrown,
  // and that will cause this test case to fail. The exception will produce a
  // message like "[...MonitorableObject.cpp:46] test_queue_A already present
  // in the node list of NULL.tree.queues". With mutex locking in
  // QueueRegister::get_queue(), this test should pass.
  // We do this check three times to increase the likelihood that we will trip
  // the race condition.

  int num_creators = 2;
  std::vector<std::thread> creators;

  for (int cdx = 0; cdx < num_creators; ++cdx) {
    creators.emplace_back([&]() { auto queue_ptr = QueueRegistry::get().get_queue<int>("test_queue_A"); }); // NOLINT
  }
  for (auto& creator : creators) {
    creator.join();
  }
  creators.clear();

  for (int cdx = 0; cdx < num_creators; ++cdx) {
    creators.emplace_back([&]() { auto queue_ptr = QueueRegistry::get().get_queue<int>("test_queue_B"); }); // NOLINT
  }
  for (auto& creator : creators) {
    creator.join();
  }
  creators.clear();

  num_creators = 3;
  for (int cdx = 0; cdx < num_creators; ++cdx) {
    creators.emplace_back([&]() { auto queue_ptr = QueueRegistry::get().get_queue<int>("test_queue_C"); }); // NOLINT
  }
  for (auto& creator : creators) {
    creator.join();
  }
  creators.clear();
}

BOOST_AUTO_TEST_SUITE_END()

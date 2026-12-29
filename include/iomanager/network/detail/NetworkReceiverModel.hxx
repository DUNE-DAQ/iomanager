#include "iomanager/Receiver.hpp"
#include "iomanager/network/NetworkIssues.hpp"
#include "iomanager/network/NetworkManager.hpp"

#include "ipm/Subscriber.hpp"
#include "logging/Logging.hpp"
#include "serialization/Serialization.hpp"
#include "utilities/Issues.hpp"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <typeinfo>
#include <utility>

namespace dunedaq::iomanager {

template<typename Datatype>
inline NetworkReceiverModel<Datatype>::NetworkReceiverModel(ConnectionId const& conn_id)
  : ReceiverConcept<Datatype>(conn_id)
{
  TLOG() << "NetworkReceiverModel created with DT! ID: " << conn_id.uid << " Addr: " << static_cast<void*>(this);
  try {
    get_receiver(std::chrono::milliseconds(1000));
  } catch (ConnectionNotFound const& ex) {
    TLOG() << "Initial connection attempt failed for uid=" << conn_id.uid << ", data_type=" << conn_id.data_type;
  }
}

template<typename Datatype>
inline NetworkReceiverModel<Datatype>::NetworkReceiverModel(NetworkReceiverModel&& other)
  : ReceiverConcept<Datatype>(other.m_conn.uid)
  , m_callback(std::move(other.m_callback))
  , m_event_loop_runner(std::move(other.m_event_loop_runner))
  , m_network_receiver_ptr(std::move(other.m_network_receiver_ptr))
{
}

template<typename Datatype>
inline Datatype
NetworkReceiverModel<Datatype>::receive(Receiver::timeout_t timeout)
{
  try {
    return read_network<Datatype>(timeout);
  } catch (ipm::ReceiveTimeoutExpired& ex) {
    throw TimeoutExpired(ERS_HERE, this->id().uid, "receive", timeout.count(), ex);
  }
}

template<typename Datatype>
inline void
NetworkReceiverModel<Datatype>::remove_callback()
{
  std::lock_guard<std::mutex> lk(m_callback_mutex);
  if (m_event_loop_runner != nullptr && m_event_loop_runner->joinable()) {
    m_event_loop_runner->request_stop();
    m_event_loop_runner->join();
  } else if (m_event_loop_runner != nullptr) {
    TLOG() << "Event loop can't be closed when removing a callback for connection \"" << this->id().uid << "\"!";
  }
  m_event_loop_runner.reset(nullptr);
  // remove function.
}

template<typename Datatype>
inline void
NetworkReceiverModel<Datatype>::subscribe(std::string topic)
{
  if (NetworkManager::get().is_pubsub_connection(this->m_conn)) {
    std::dynamic_pointer_cast<ipm::Subscriber>(m_network_receiver_ptr)->subscribe(topic);
  }
}

template<typename Datatype>
inline void
NetworkReceiverModel<Datatype>::unsubscribe(std::string topic)
{
  if (NetworkManager::get().is_pubsub_connection(this->m_conn)) {
    std::dynamic_pointer_cast<ipm::Subscriber>(m_network_receiver_ptr)->unsubscribe(topic);
  }
}

template<typename Datatype>
inline bool
NetworkReceiverModel<Datatype>::is_ready_for_receiving(Receiver::timeout_t timeout)
{
  get_receiver(timeout);
  return (m_network_receiver_ptr != nullptr);
}

template<typename Datatype>
inline bool
NetworkReceiverModel<Datatype>::is_pubsub_connection()
{
  return NetworkManager::get().is_pubsub_connection(this->id());
}

template<typename Datatype>
inline void
NetworkReceiverModel<Datatype>::get_receiver(Receiver::timeout_t timeout)
{
  // get network resources
  auto start = std::chrono::steady_clock::now();
  while (m_network_receiver_ptr == nullptr &&
         std::chrono::duration_cast<Receiver::timeout_t>(std::chrono::steady_clock::now() - start) < timeout) {

    try {
      m_network_receiver_ptr = NetworkManager::get().get_receiver(this->id());
    } catch (ConnectionNotFound const& ex) {
      m_network_receiver_ptr = nullptr;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
}

template<typename Datatype>
template<typename MessageType>
inline typename std::enable_if<serialization::is_serializable<MessageType>::value, MessageType>::type
NetworkReceiverModel<Datatype>::read_network(Receiver::timeout_t const& timeout)
{
  std::lock_guard<std::mutex> lk(m_receive_mutex);
  get_receiver(timeout);

  if (m_network_receiver_ptr == nullptr) {
    throw ConnectionInstanceNotFound(ERS_HERE, this->id().uid);
  }

  auto response = m_network_receiver_ptr->receive(timeout);
  if (response.data.size() > 0) {
    return serialization::deserialize<MessageType>(response.data);
  }

  throw TimeoutExpired(ERS_HERE, this->id().uid, "network receive", timeout.count());
  return MessageType();
}

template<typename Datatype>
template<typename MessageType>
inline typename std::enable_if<!serialization::is_serializable<MessageType>::value, MessageType>::type
NetworkReceiverModel<Datatype>::read_network(Receiver::timeout_t const&)
{
  throw NetworkMessageNotSerializable(ERS_HERE, typeid(MessageType).name()); // NOLINT(runtime/rtti)
  return MessageType();
}

template<typename Datatype>
template<typename MessageType>
inline typename std::enable_if<serialization::is_serializable<MessageType>::value, std::optional<MessageType>>::type
NetworkReceiverModel<Datatype>::try_read_network(Receiver::timeout_t const& timeout)
{
  std::lock_guard<std::mutex> lk(m_receive_mutex);
  get_receiver(timeout);
  if (m_network_receiver_ptr == nullptr) {
    TLOG_DEBUG(5) << ConnectionInstanceNotFound(ERS_HERE, this->id().uid);
    return std::nullopt;
  }

  ipm::Receiver::Response res;
  res = m_network_receiver_ptr->receive(timeout, ipm::Receiver::s_any_size, true);

  if (res.data.size() > 0) {
    return std::make_optional<MessageType>(serialization::deserialize<MessageType>(res.data));
  }

  return std::nullopt;
}

template<typename Datatype>
template<typename MessageType>
inline typename std::enable_if<!serialization::is_serializable<MessageType>::value, std::optional<MessageType>>::type
NetworkReceiverModel<Datatype>::try_read_network(Receiver::timeout_t const&)
{
  ers::error(NetworkMessageNotSerializable(ERS_HERE, typeid(MessageType).name())); // NOLINT(runtime/rtti)
  return std::nullopt;
}

template<typename Datatype>
template<typename MessageType>
inline typename std::enable_if<serialization::is_serializable<MessageType>::value, void>::type
NetworkReceiverModel<Datatype>::add_callback_impl(std::function<void(MessageType&)> callback)
{
  remove_callback();
  {
    // This ensures that add_callback_impl and remove_callback are not processing concurrently
    std::lock_guard<std::mutex> lk(m_callback_mutex);
  }
  TLOG() << "Registering callback for connection \"" << this->id().uid << "\".";
  m_callback = callback;
  // start event loop (thread that calls when receive happens). remove_callback() is called in the destructor, so this
  // will never go out-of-scope while this is running
  m_event_loop_runner = std::make_unique<std::jthread>([&](std::stop_token token) {
    std::optional<Datatype> message;
    while (!token.stop_requested() || message) {
      try {
        // 0 timeout when we are trying to stop
        message = try_read_network<Datatype>(token.stop_requested() ? std::chrono::milliseconds(0)
                                                                    : std::chrono::milliseconds(20));
        if (message) {
          m_callback(*message);
        }
      } catch (const ers::Issue&) {
        // Intentionally ignoring any ers::Issues that might have been raised
        ;
      }
    }
  });
  auto handle = m_event_loop_runner->native_handle();
  std::string name = "N_" + this->id().uid;
  name.resize(15);
  auto rc = pthread_setname_np(handle, name.c_str());
  if (rc != 0) {
    std::ostringstream s;
    s << "The name " << name << " provided for the thread is too long.";
    ers::warning(utilities::ThreadingIssue(ERS_HERE, s.str()));
  }
}

template<typename Datatype>
template<typename MessageType>
inline typename std::enable_if<!serialization::is_serializable<MessageType>::value, void>::type
NetworkReceiverModel<Datatype>::add_callback_impl(std::function<void(MessageType&)>)
{
  throw NetworkMessageNotSerializable(ERS_HERE, typeid(MessageType).name()); // NOLINT(runtime/rtti)
}

} // namespace dunedaq::iomanager

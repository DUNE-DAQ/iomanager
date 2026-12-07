#include "iomanager/network/ConfigClient.hpp"
#include "iomanager/network/NetworkManager.hpp"
#include "iomanager/network/NetworkReceiverModel.hpp"
#include "iomanager/network/NetworkSenderModel.hpp"
#include "iomanager/queue/QueueReceiverModel.hpp"
#include "iomanager/queue/QueueRegistry.hpp"
#include "iomanager/queue/QueueSenderModel.hpp"

#include "nlohmann/json.hpp"

#include <cstdlib>
#include <map>
#include <memory>
#include <regex>
#include <string>

namespace dunedaq {

namespace iomanager {

template<typename Datatype>
inline void
IOManager::add_callback(ConnectionId const& id, std::function<void(Datatype&)> callback)
{
  auto receiver = get_receiver<Datatype>(id);
  receiver->add_callback(callback);
}

template<typename Datatype>
inline std::shared_ptr<ReceiverConcept<Datatype>>
IOManager::get_receiver(std::string const& uid)
{
  auto data_type = datatype_to_string<Datatype>();
  ConnectionId id;
  id.uid = uid;
  id.data_type = data_type;
  id.session = m_session;
  return get_receiver<Datatype>(id);
}
template<typename Datatype>
inline std::shared_ptr<ReceiverConcept<Datatype>>
IOManager::get_receiver(std::string const& uid, std::string const& tag)
{
  auto data_type = datatype_to_string<Datatype>();
  ConnectionId id;
  id.uid = uid;
  id.data_type = data_type;
  id.session = m_session;
  id.tag = tag;
  return get_receiver<Datatype>(id);
}

template<typename Datatype>
inline std::shared_ptr<ReceiverConcept<Datatype>>
IOManager::get_receiver(ConnectionId id)
{
  if (id.data_type != datatype_to_string<Datatype>()) {
    throw DatatypeMismatch(ERS_HERE, id.uid, id.data_type, datatype_to_string<Datatype>());
  }

  if (id.session == "") {
    id.session = m_session;
  }

  static std::mutex dt_receiver_mutex;
  std::lock_guard<std::mutex> lk(dt_receiver_mutex);

  if (!m_receivers.count(id)) {
    if (QueueRegistry::get().has_queue(id.uid, id.data_type)) { // if queue
      TLOG() << "Creating QueueReceiverModel for uid " << id.uid << ", datatype " << id.data_type;
      m_receivers[id] = std::make_shared<QueueReceiverModel<Datatype>>(id);
    } else {
      TLOG() << "Creating NetworkReceiverModel for uid " << id.uid << ", datatype " << id.data_type << " in session "
             << id.session;
      m_receivers[id] = std::make_shared<NetworkReceiverModel<Datatype>>(id);
    }
  }
  return std::dynamic_pointer_cast<ReceiverConcept<Datatype>>(m_receivers[id]); // NOLINT
}

template<typename Datatype>
inline std::shared_ptr<SenderConcept<Datatype>>
IOManager::get_sender(std::string const& uid)
{
  auto data_type = datatype_to_string<Datatype>();
  ConnectionId id;
  id.uid = uid;
  id.data_type = data_type;
  id.session = m_session;
  return get_sender<Datatype>(id);
}

template<typename Datatype>
inline std::shared_ptr<SenderConcept<Datatype>>
IOManager::get_sender(ConnectionId id)
{
  if (id.data_type != datatype_to_string<Datatype>()) {
    throw DatatypeMismatch(ERS_HERE, id.uid, id.data_type, datatype_to_string<Datatype>());
  }

  if (id.session == "") {
    id.session = m_session;
  }

  static std::mutex dt_sender_mutex;
  std::lock_guard<std::mutex> lk(dt_sender_mutex);

  if (!m_senders.count(id)) {
    if (QueueRegistry::get().has_queue(id.uid, id.data_type)) { // if queue
      TLOG() << "Creating QueueSenderModel for uid " << id.uid << ", datatype " << id.data_type;
      m_senders[id] = std::make_shared<QueueSenderModel<Datatype>>(id);
    } else {
      TLOG() << "Creating NetworkSenderModel for uid " << id.uid << ", datatype " << id.data_type << " in session "
             << id.session;
      m_senders[id] = std::make_shared<NetworkSenderModel<Datatype>>(id);
    }
  }
  return std::dynamic_pointer_cast<SenderConcept<Datatype>>(m_senders[id]);
}

template<typename Datatype>
inline void
IOManager::add_callback(std::string const& uid, std::function<void(Datatype&)> callback)
{
  auto receiver = get_receiver<Datatype>(uid);
  receiver->add_callback(callback);
}

template<typename Datatype>
inline void
IOManager::add_callback(std::string const& uid, std::string const& tag, std::function<void(Datatype&)> callback)
{
  auto receiver = get_receiver<Datatype>(uid, tag);
  receiver->add_callback(callback);
}

template<typename Datatype>
inline void
IOManager::remove_callback(ConnectionId const& id)
{
  auto receiver = get_receiver<Datatype>(id);
  receiver->remove_callback();
}

template<typename Datatype>
inline void
IOManager::remove_callback(std::string const& uid)
{
  auto receiver = get_receiver<Datatype>(uid);
  receiver->remove_callback();
}
template<typename Datatype>
inline void
IOManager::remove_callback(std::string const& uid, std::string const& tag)
{
  auto receiver = get_receiver<Datatype>(uid, tag);
  receiver->remove_callback();
}

template<typename Datatype>
inline void
IOManager::check_sender_readiness(std::string const& uid, IOManager::timeout_t timeout)
{
  bool is_ready = false;
  TLOG_DEBUG(0) << "Checking sender readiness for connection " << uid;

  // check that the requested sender is ready
  auto sender = get_sender<Datatype>(uid);
  is_ready = sender->is_ready_for_sending(timeout);
  TLOG_DEBUG(0) << "The sender for \"" << uid << "\" " << (is_ready ? "is" : "is not") << " ready.";

  // Also check that a corresponding receiver would be ready.
  // This checks that the registration of a network connection with the
  // ConnectivityService is done, etc.
  // This is only done when the sender is the "bind" side of the connection,
  // i.e. when the connection is pub-sub.
  if (sender->is_pubsub_connection()) {
    auto receiver = get_receiver<Datatype>(uid);
    is_ready = receiver->is_ready_for_receiving(timeout);
    TLOG_DEBUG(0) << "The receiver for \"" << uid << "\" " << (is_ready ? "is" : "is not") << " ready.";
  }
}

template<typename Datatype>
inline void
IOManager::check_receiver_readiness(std::string const& uid, IOManager::timeout_t timeout)
{
  bool is_ready = false;
  TLOG_DEBUG(0) << "Checking receiver readiness for connection " << uid;

  // check that the requested receiver is ready
  auto receiver = get_receiver<Datatype>(uid);
  is_ready = receiver->is_ready_for_receiving(timeout);
  TLOG_DEBUG(0) << "The receiver for \"" << uid << "\" " << (is_ready ? "is" : "is not") << " ready.";

  // Also check that a corresponding sender would be ready.
  // This checks that the registration of a network connection with the
  // ConnectivityService is done, etc.
  // This is only done when the receiver is the "bind" side of the connection,
  // i.e. when the connection is a network connection and *not* pub-sub.
  auto data_type = datatype_to_string<Datatype>();
  if (!QueueRegistry::get().has_queue(uid, data_type) && !receiver->is_pubsub_connection()) {
    auto sender = get_sender<Datatype>(uid);
    is_ready = sender->is_ready_for_sending(timeout);
    TLOG_DEBUG(0) << "The sender for \"" << uid << "\" " << (is_ready ? "is" : "is not") << " ready.";
  }
}

} // namespace iomanager

// Helper functions
[[maybe_unused]] static std::shared_ptr<iomanager::IOManager> // NOLINT(build/namespaces)
get_iomanager()
{
  return iomanager::IOManager::get();
}

template<typename Datatype>
static std::shared_ptr<iomanager::SenderConcept<Datatype>> // NOLINT(build/namespaces)
get_iom_sender(iomanager::ConnectionId const& id)
{
  return iomanager::IOManager::get()->get_sender<Datatype>(id);
}

template<typename Datatype>
static std::shared_ptr<iomanager::ReceiverConcept<Datatype>> // NOLINT(build/namespaces)
get_iom_receiver(iomanager::ConnectionId const& id)
{
  return iomanager::IOManager::get()->get_receiver<Datatype>(id);
}

template<typename Datatype>
static std::shared_ptr<iomanager::SenderConcept<Datatype>> // NOLINT(build/namespaces)
get_iom_sender(std::string const& uid)
{
  return iomanager::IOManager::get()->get_sender<Datatype>(uid);
}

template<typename Datatype>
static std::shared_ptr<iomanager::ReceiverConcept<Datatype>> // NOLINT(build/namespaces)
get_iom_receiver(std::string const& uid)
{
  return iomanager::IOManager::get()->get_receiver<Datatype>(uid);
}
} // namespace dunedaq

#ifndef EYEVM_TEST_ALLOCATION_FAULT_HPP
#define EYEVM_TEST_ALLOCATION_FAULT_HPP

class AllocationFailure {
  public:
    explicit AllocationFailure(int remaining) noexcept;
    ~AllocationFailure();

    AllocationFailure(const AllocationFailure&) = delete;
    AllocationFailure& operator=(const AllocationFailure&) = delete;

  private:
    int previous;
};

#endif

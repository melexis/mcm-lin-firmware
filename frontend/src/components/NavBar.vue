<script setup>
import { RouterLink } from 'vue-router';
</script>

<template>
  <nav class="navbar navbar-expand-lg navbar-dark sticky-top">
    <div class="container">
      <router-link
        class="navbar-brand text-decoration-none"
        to="/webapp"
      >
        Melexis Compact Master
      </router-link>
      <button
        class="navbar-toggler"
        type="button"
        data-bs-toggle="collapse"
        data-bs-target="#navbarContent"
        aria-controls="navbarContent"
        aria-expanded="false"
      >
        <span class="navbar-toggler-icon" />
      </button>
      <div
        id="navbarContent"
        class="collapse navbar-collapse"
      >
        <ul class="navbar-nav ms-auto">
          <li class="nav-item dropdown active">
            <a
              class="nav-link dropdown-toggle"
              href="#"
              role="button"
              data-bs-toggle="dropdown"
              aria-expanded="false"
            >
              LIN
            </a>
            <ul class="dropdown-menu">
              <li>
                <router-link
                  class="dropdown-item"
                  :to="{ name: 'lin-commander' }"
                >
                  commander
                </router-link>
              </li>
              <li>
                <router-link
                  class="dropdown-item"
                  :to="{ name: 'lin-loader' }"
                >
                  programmer
                </router-link>
              </li>
            </ul>
          </li>
          <li class="nav-item dropdown active">
            <a
              class="nav-link dropdown-toggle"
              href="#"
              role="button"
              data-bs-toggle="dropdown"
              aria-expanded="false"
            >
              PPM
            </a>
            <ul class="dropdown-menu">
              <li>
                <router-link
                  class="dropdown-item"
                  :to="{ name: 'ppm-one2one' }"
                >
                  one2one programmer
                </router-link>
              </li>
            </ul>
          </li>
          <li class="nav-item dropdown active">
            <a
              id="navbarDropdown0"
              class="nav-link dropdown-toggle"
              href="#"
              role="button"
              data-bs-toggle="dropdown"
              aria-haspopup="true"
              aria-expanded="false"
            >
              System
            </a>
            <div
              class="dropdown-menu"
              aria-labelledby="navbarDropdown"
            >
              <li>
                <router-link
                  class="dropdown-item"
                  :to="{ name: 'system-details' }"
                >
                  details
                </router-link>
              </li>
              <li><hr class="dropdown-divider"></li>
              <li>
                <router-link
                  class="dropdown-item"
                  :to="{ name: 'system-config' }"
                >
                  configuration
                </router-link>
              </li>
              <li><hr class="dropdown-divider"></li>
              <li>
                <router-link
                  class="dropdown-item"
                  :to="{ name: 'system-reboot' }"
                >
                  reboot
                </router-link>
              </li>
            </div>
          </li>
        </ul>
      </div>
    </div>
  </nav>
</template>

<style scoped>
  .navbar{
    background-image: radial-gradient(circle at 50% 0,#004159,#002839 59%);
    font-weight: bold;
    margin-bottom: 0px;
    padding-left:0
  }
  .nav-link {
    color: #fff;
  }
  .dropdown-menu.show{
    background-color: #00354b;
  }
  .dropdown-item{
    color: #fff;
    font-weight: bold;
  }
  .dropdown-item:hover {
    color: #00354b;
  }
  .dropdown-divider {
    border-color: #fff;
  }
</style>
